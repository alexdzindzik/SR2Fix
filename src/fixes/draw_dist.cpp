#include "fixes/draw_dist.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>

#include "core/log.h"
#include "fixes/overlay.h"
#include "fixes/ui_lang.h"
#include "fixes/debug_vars.h"

namespace sr2fix {
namespace draw_dist {
namespace {

bool g_enabled = false;
float g_scale = 2.0f;
int g_key = 0x7A;  // F11: alterna entre o original (1.0) e FadeScale
volatile float* g_var = nullptr;
float g_shadow = 0.0f;  // 0 = o jogo decide (cerca de 125 m)
volatile float* g_shadowVar = nullptr;

const char kName[] = "City Render Fade Dist Scale";
const char kShadowName[] = "City Shadow Dist";

bool Readable(DWORD prot) {
    if (prot & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    return (prot & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                    PAGE_EXECUTE_WRITECOPY)) != 0;
}

bool Writable(DWORD prot) {
    return (prot & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

// Percorre as regioes legiveis da imagem do exe chamando fn(ptr, size, base).
template <class Fn>
void ForEachRegion(uintptr_t start, uintptr_t end, Fn fn) {
    MEMORY_BASIC_INFORMATION mbi;
    for (uintptr_t p = start; p < end && VirtualQuery(reinterpret_cast<void*>(p), &mbi, sizeof(mbi));
         p = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize) {
        if (mbi.State == MEM_COMMIT && Readable(mbi.Protect)) {
            uintptr_t b = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
            size_t size = static_cast<size_t>(std::min<uintptr_t>(end, b + mbi.RegionSize) - b);
            fn(reinterpret_cast<const uint8_t*>(b), size, static_cast<uint32_t>(b));
        }
    }
}

bool InImage(uintptr_t a, uintptr_t start, uintptr_t end, size_t len, bool needWrite) {
    if (a < start || a + len > end) return false;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(reinterpret_cast<void*>(a), &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT) return false;
    return needWrite ? Writable(mbi.Protect) : Readable(mbi.Protect);
}

// Acha a variavel float de debug com esse nome. ok(valor atual) confirma que o valor e plausivel.
volatile float* Locate(const char* varName, const char* tag, bool (*ok)(float)) {
    HMODULE exe = GetModuleHandleW(nullptr);
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exe);
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const uint8_t*>(exe) + dos->e_lfanew);
    uintptr_t start = reinterpret_cast<uintptr_t>(exe), end = start + nt->OptionalHeader.SizeOfImage;

    uint32_t name = 0;
    int nameHits = 0;
    ForEachRegion(start, end, [&](const uint8_t* p, size_t n, uint32_t base) {
        uint32_t a = debug_vars::FindString(p, n, base, varName);
        if (a) {
            name = a;
            ++nameHits;
        }
    });
    if (nameHits != 1) {
        LOG_W("[%s] Nome \"%s\" encontrado %d vezes no exe (esperado 1); nada alterado", tag, varName, nameHits);
        return nullptr;
    }
    uint32_t setter = 0;
    int entryHits = 0;
    ForEachRegion(start, end, [&](const uint8_t* p, size_t n, uint32_t) {
        uint32_t s = debug_vars::FindEntry(p, n, name, debug_vars::kTypeFloat);
        if (s) {
            setter = s;
            ++entryHits;
        }
    });
    if (entryHits != 1 || !InImage(setter, start, end, 14, false)) {
        LOG_W("[%s] Entrada da tabela de debug para \"%s\" nao encontrada (%d); nada alterado", tag, varName,
              entryHits);
        return nullptr;
    }
    uint32_t var = 0;
    if (!debug_vars::ParseFloatSetter(reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(setter)), 14, &var) ||
        !InImage(var, start, end, 4, true)) {
        LOG_W("[%s] Setter de \"%s\" em 0x%08X com formato inesperado; nada alterado", tag, varName, setter);
        return nullptr;
    }
    volatile float* f = reinterpret_cast<volatile float*>(static_cast<uintptr_t>(var));
    float cur = *f;
    if (!ok(cur)) {
        LOG_W("[%s] \"%s\" em 0x%08X tem valor estranho (%f); nada alterado", tag, varName, var, cur);
        return nullptr;
    }
    LOG_I("[%s] \"%s\" achada: setter 0x%08X, variavel 0x%08X (valor atual %.2f)", tag, varName, setter, var, cur);
    return f;
}

bool GameHasFocus() {
    DWORD pid = 0;
    HWND fg = GetForegroundWindow();
    if (fg) GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

bool FadeOk(float v) { return v > 0.05f && v < 20.0f; }
// O jogo usa -1 ("usar o padrao", que hoje da 125 m) ou uma distancia positiva.
bool ShadowOk(float v) { return v == -1.0f || (v > 0.0f && v < 5000.0f); }

// O jogo regrava a distancia das sombras de vez em quando; confere 4 vezes por segundo e reaplica a do ini.
DWORD WINAPI ShadowThread(void*) {
    long resets = 0;
    float written = -12345.0f;
    for (;;) {
        float want = g_shadow > 0.0f ? g_shadow : -1.0f;  // -1 = padrao do jogo
        float cur = *g_shadowVar;
        if (cur != want) {
            *g_shadowVar = want;
            bool ours = cur == written;  // mudanca nossa (ini recarregado), nao do jogo
            written = want;
            if (ours) continue;
            ++resets;
            if (resets <= 5 || resets % 50 == 0)
                LOG_I("[Sombras] O jogo voltou a distancia para %.1f; reaplicado %.1f (%ld vezes)", cur, want, resets);
        }
        Sleep(250);
    }
}

// Mesma ideia para a escala do fade da cidade, com a tecla que alterna entre a escala do ini e a original.
DWORD WINAPI KeepThread(void*) {
    long resets = 0;
    bool on = true, keyDown = false;
    *g_var = g_scale;
    for (;;) {
        bool down = g_key && (GetAsyncKeyState(g_key) & 0x8000) != 0;
        if (down && !keyDown && GameHasFocus()) {
            on = !on;
            *g_var = on ? g_scale : 1.0f;
            LOG_I("[Draw] Tecla: distancia de desenho %s (x%.2f)", on ? "aumentada" : "original", on ? g_scale : 1.0f);
            overlay::Notify(ui_lang::T("Dist\xE2ncia de desenho: %s"), ui_lang::T(on ? "AUMENTADA" : "ORIGINAL"));
        }
        keyDown = down;
        float want = on ? g_scale : 1.0f;
        float cur = *g_var;
        if (cur != want) {
            *g_var = want;
            ++resets;
            if (resets <= 5 || resets % 50 == 0)
                LOG_I("[Draw] O jogo voltou a escala para %.2f; reaplicado x%.2f (%ld vezes)", cur, want, resets);
        }
        Sleep(50);
    }
}

}  // namespace

void Configure(bool enabled, float fadeScale, int toggleKey, float shadowDistance) {
    g_enabled = enabled;
    g_key = toggleKey;
    g_scale = fadeScale;
    g_shadow = shadowDistance;
}

static void StartThread(LPTHREAD_START_ROUTINE fn) {
    HANDLE t = CreateThread(nullptr, 0, fn, nullptr, 0, nullptr);
    if (t) {
        SetThreadPriority(t, THREAD_PRIORITY_LOWEST);
        CloseHandle(t);
    }
}

void ReloadShadows(float shadowDistance) {
    if (shadowDistance == g_shadow) return;
    g_shadow = shadowDistance;
    if (!g_shadowVar && shadowDistance > 0.0f) {
        g_shadowVar = Locate(kShadowName, "Sombras", ShadowOk);
        if (g_shadowVar) StartThread(ShadowThread);
    }
    LOG_I("[Sombras] Distancia das sombras pelo ini: %s", shadowDistance > 0.0f ? "nova" : "padrao do jogo");
}

void Start() {
    if (g_shadow > 0.0f) {
        g_shadowVar = Locate(kShadowName, "Sombras", ShadowOk);
        if (g_shadowVar) {
            LOG_I("[Sombras] Distancia das sombras %.0f m (o jogo usa cerca de 125)", g_shadow);
            StartThread(ShadowThread);
        }
    }
    if (!g_enabled) return;
    g_var = Locate(kName, "Draw", FadeOk);
    if (!g_var) return;
    LOG_I("[Draw] Distancia de desenho x%.2f (FadeScale)", g_scale);
    StartThread(KeepThread);
}

}  // namespace draw_dist
}  // namespace sr2fix
