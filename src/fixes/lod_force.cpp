#include "fixes/lod_force.h"

#include <windows.h>

#include <cstdint>
#include <cstring>

#include "core/log.h"
#include "fixes/overlay.h"
#include "fixes/ui_lang.h"
#include "core/patch.h"
#include "fixes/loose_rules.h"
#include "fixes/toggle_rules.h"

namespace sr2fix {
namespace lod_force {
namespace {

bool g_meshIni = false;        // MaxDetail do ini (a tecla muda so g_mesh)
volatile bool g_mesh = false;
bool g_shaderNight = false;
int g_key = 0;
bool g_installed = false;
volatile LONG g_calls = 0;    // escolhas feitas (instancia x quadro)
volatile LONG g_raised = 0;   // escolhas em que o original daria um modelo mais simples

uintptr_t ScanExe(const uint8_t* pat, const char* mask, int* hits) {
    HMODULE exe = GetModuleHandleW(nullptr);
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exe);
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const uint8_t*>(exe) + dos->e_lfanew);
    uintptr_t start = reinterpret_cast<uintptr_t>(exe), end = start + nt->OptionalHeader.SizeOfImage;
    size_t n = std::strlen(mask);
    uintptr_t found = 0;
    *hits = 0;
    MEMORY_BASIC_INFORMATION mbi;
    for (uintptr_t p = start; p < end && VirtualQuery(reinterpret_cast<void*>(p), &mbi, sizeof(mbi));
         p = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize) {
        if (mbi.State != MEM_COMMIT || !(mbi.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE))) continue;
        const uint8_t* b = static_cast<const uint8_t*>(mbi.BaseAddress);
        for (size_t i = 0; i + n <= mbi.RegionSize; ++i)
            if (loose_rules::MatchAt(b + i, pat, mask, n)) {
                found = reinterpret_cast<uintptr_t>(b + i);
                ++*hits;
            }
    }
    return found;
}

// Instancia com modelos de detalhe (campos usados pela funcao original do jogo):
//   +0x70 -> recurso; recurso+0x1c (int16) = quantos modelos
//   +0x330 float distancia; +0x334 int quantos limites; +0x338 float limites[]
//   +0x348 byte modelo escolhido neste quadro (0xFF = ainda nao); +0x349 byte modelo imposto pelo jogo (0xFF = nenhum)
// Copia fiel da escolha original; com g_mesh ligado devolve sempre 0 (o mais detalhado).
int OriginalChoice(uint8_t* inst);

// Entra no lugar da funcao do jogo (thiscall: inst em ecx, edx ignorado). O byte +0x348 evita escolher 2 vezes no quadro.
int __fastcall SelectLod(uint8_t* inst, void*) {
    uint8_t& cur = inst[0x348];
    if (cur != 0xFF) return cur;
    InterlockedIncrement(&g_calls);
    if (g_mesh) {
        if (OriginalChoice(inst) > 0) InterlockedIncrement(&g_raised);
        cur = 0;
        return 0;
    }
    cur = static_cast<uint8_t>(OriginalChoice(inst));
    return cur;
}

int OriginalChoice(uint8_t* inst) {
    uint8_t forced = inst[0x349];
    if (forced != 0xFF) return forced;
    float dist = *reinterpret_cast<float*>(inst + 0x330);
    int count = *reinterpret_cast<int*>(inst + 0x334);
    const float* lim = reinterpret_cast<const float*>(inst + 0x338);
    int idx = 0;
    while (idx < count && !(lim[idx] >= dist)) ++idx;  // como o fcompp original (NaN segue)
    const uint8_t* res = *reinterpret_cast<uint8_t**>(inst + 0x70);
    int maxIdx = *reinterpret_cast<const int16_t*>(res + 0x1c) - 1;
    return idx < maxIdx ? idx : maxIdx;
}

// Inicio da funcao original de escolha (0xD09830 nesta build); unico no exe.
const uint8_t kSelPat[] = {0x80, 0xB9, 0x48, 0x03, 0x00, 0x00, 0xFF, 0x75, 0x6A, 0x8A, 0x81, 0x49, 0x03, 0x00, 0x00,
                           0x3C, 0xFF, 0x74, 0x0A, 0x88, 0x81, 0x48, 0x03, 0x00, 0x00};
const char kSelMask[] = "xxxxxxxxxxxxxxxxxxxxxxxxx";

// Nivel de shader automatico pela hora: cmp [auto],0; je; mov eax,[fim]; mov ecx,[inicio]; push; push; call
// (hora dentro?); add esp,8; neg al; sbb eax,eax (-> -1 a noite, 0 de dia); mov [nivel],eax
const uint8_t kShaderPat[] = {0x80, 0x3D, 0, 0, 0, 0, 0x00, 0x74, 0x1E, 0xA1, 0, 0, 0, 0, 0x8B, 0x0D, 0, 0, 0, 0,
                              0x50, 0x51, 0xE8, 0, 0, 0, 0, 0x83, 0xC4, 0x08, 0xF6, 0xD8, 0x1B, 0xC0, 0xA3};
const char kShaderMask[] = "xx????xxxx????xx????xxx????xxxxxxxx";

bool GameHasFocus() {
    DWORD pid = 0;
    HWND fg = GetForegroundWindow();
    if (fg) GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

// Le a tecla do detalhe maximo e, a cada 30 s, registra quantas escolhas foram mudadas.
DWORD WINAPI KeyThread(void*) {
    bool was = false;
    DWORD last = GetTickCount();
    for (;;) {
        if (GetTickCount() - last >= 30000) {
            last = GetTickCount();
            LONG c = InterlockedExchange(&g_calls, 0), r = InterlockedExchange(&g_raised, 0);
            LOG_I("[LOD] 30 s: %ld escolhas de modelo; %ld delas subiram para o detalhe maximo (%.0f%%)", c, r,
                  c ? 100.0 * r / c : 0.0);
        }
        bool down = g_key && (GetAsyncKeyState(g_key) & 0x8000) != 0;
        if (down && !was && GameHasFocus()) {
            g_mesh = !g_mesh;
            LOG_I("[LOD] Tecla: modelos %s", g_mesh ? "sempre no detalhe maximo" : "pela distancia (original)");
            overlay::Notify(ui_lang::T("Detalhe m\xE1ximo dos modelos: %s"), ui_lang::T(g_mesh ? "LIGADO" : "DESLIGADO"));
        }
        was = down;
        Sleep(50);
    }
}

}  // namespace

void Configure(bool meshLod, bool shaderNight, int toggleKey) {
    g_mesh = g_meshIni = meshLod;
    g_shaderNight = shaderNight;
    g_key = toggleKey;
}

void Reload(bool meshLod) {
    bool next = toggle_rules::AfterReload(g_mesh, g_meshIni, meshLod);
    g_meshIni = meshLod;
    if (next == g_mesh) return;
    g_mesh = next;
    LOG_I("[LOD] Ini recarregado: modelos %s%s", meshLod ? "no detalhe maximo" : "pela distancia",
          g_installed ? "" : " (desvio nao instalado; vale ao reabrir o jogo)");
}

void Start() {
    // O desvio fica sempre instalado (a copia e fiel ao original): assim a tecla e o ini funcionam ao vivo.
    int hits = 0;
    uintptr_t sel = ScanExe(kSelPat, kSelMask, &hits);
    if (hits != 1) {
        LOG_W("[LOD] Funcao de escolha de modelo achada %d vezes (esperado 1); nada alterado", hits);
    } else {
        uint8_t jmp[5] = {0xE9};
        int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&SelectLod) - (sel + 5));
        std::memcpy(jmp + 1, &rel, 4);
        if (patch::Write("LOD", "Escolha do nivel de detalhe do modelo", sel, jmp, 5)) {
            g_installed = true;
            LOG_I("[LOD] Escolha de modelo desviada em 0x%08X; detalhe maximo %s", static_cast<unsigned>(sel),
                  g_mesh ? "ligado" : "desligado");
            {
                HANDLE t = CreateThread(nullptr, 0, KeyThread, nullptr, 0, nullptr);
                if (t) CloseHandle(t);
            }
        }
    }
    if (g_shaderNight) {
        uintptr_t s = ScanExe(kShaderPat, kShaderMask, &hits);
        if (hits != 1) {
            LOG_W("[LOD] Nivel de shader pela hora achado %d vezes (esperado 1); nada alterado", hits);
        } else {
            const uint8_t xorEax[4] = {0x31, 0xC0, 0x90, 0x90};  // neg al; sbb eax,eax -> xor eax,eax (nivel do dia)
            if (patch::Write("LOD", "Nivel de shader a noite", s + 30, xorEax, 4))
                LOG_I("[LOD] Shaders a noite no mesmo nivel do dia (0x%08X)", static_cast<unsigned>(s + 30));
        }
    }
}

}  // namespace lod_force
}  // namespace sr2fix
