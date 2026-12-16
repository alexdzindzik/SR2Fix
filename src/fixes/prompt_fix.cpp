#include "fixes/prompt_fix.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "core/log.h"
#include "core/patch.h"
#include "fixes/kbm_watch.h"
#include "fixes/loose_rules.h"
#include "fixes/prompt_rules.h"

namespace sr2fix {
namespace prompt_fix {
namespace {

bool g_enabled = false;
volatile int g_mode = 0;
volatile LONG g_padActive = 0;

typedef const wchar_t*(__cdecl* MarkupFn)(const int*, int);
MarkupFn o_Markup = nullptr;
const int32_t* g_table = nullptr;  // {tecla, botao do pad} por comando
uint32_t g_count = 0;

// Texto devolvido ao jogo: anel de buffers (o jogo tambem usa um anel e copia o texto logo depois).
const int kRing = 32, kLen = 160;
wchar_t g_ring[kRing][kLen];
volatile LONG g_ringPos = 0;
volatile LONG g_swaps = 0;

const wchar_t kKeyMarkup[] = L"[format][scale:0.7][image:ui_ctrl_PC_key_%s][/format]";

// Registra uma vez por comando como ele foi trocado (para achar prompts que ficam no teclado).
volatile LONG g_bindLogged[128];
int g_over[128];  // [Prompts] Buttons: comando -> botao (-1 = usar a tabela do jogo)
void NoteBind(int bind, int sib, int pad) {
    if (bind < 0 || bind >= 128 || InterlockedExchange(&g_bindLogged[bind], 1)) return;
    int key = g_table[bind * 2];
    if (sib == -1)
        LOG_I("[Prompts] Comando %d (tecla DIK 0x%02X) -> %s (pelo ini, Buttons)", bind, key, prompt_rules::PadImage(pad));
    else if (pad < 0)
        LOG_W("[Prompts] Comando %d (tecla DIK 0x%02X) sem botao no controle; prompt fica com a tecla", bind, key);
    else if (sib != bind)
        LOG_I("[Prompts] Comando %d (tecla DIK 0x%02X) so de teclado: usando o botao %s do comando %d", bind, key,
              prompt_rules::PadImage(pad), sib);
    else
        LOG_I("[Prompts] Comando %d (tecla DIK 0x%02X) -> %s", bind, key, prompt_rules::PadImage(pad));
}

// O jogo pede o texto da tecla de um comando. Com o controle em uso, devolve a imagem do botao; se algum comando nao tiver
// botao, segue a funcao original.
const wchar_t* __cdecl H_Markup(const int* binds, int count) {
    if (g_padActive && binds && count > 0 && count <= 8) {
        int pads[8];
        bool ok = true;
        for (int i = 0; i < count; ++i) {
            if (binds[i] < 0 || static_cast<uint32_t>(binds[i]) >= g_count) {
                ok = false;
                break;
            }
            int sib = 0;
            if (binds[i] < 128 && g_over[binds[i]] >= 0) pads[i] = g_over[binds[i]], sib = -1;
            else pads[i] = prompt_rules::PadFor(g_table, g_count, binds[i], &sib);
            NoteBind(binds[i], sib, pads[i]);
        }
        const char* img = ok ? prompt_rules::GroupImage(pads, count) : nullptr;
        if (img) {
            LONG slot = (InterlockedIncrement(&g_ringPos) & 0x7FFFFFFF) % kRing;
            _snwprintf_s(g_ring[slot], kLen, _TRUNCATE, L"[format][scale:0.85][image:%hs][/format]", img);
            if (InterlockedIncrement(&g_swaps) <= 3) LOG_I("[Prompts] Tecla trocada pelo botao: %hs", img);
            return g_ring[slot];
        }
    }
    return o_Markup(binds, count);
}

bool Readable(DWORD prot) {
    if (prot & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    return (prot & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                    PAGE_EXECUTE_WRITECOPY)) != 0;
}

// Procura bytes em todas as regioes legiveis da imagem do exe; exige uma unica ocorrencia (alinhada em align).
uintptr_t FindUnique(uintptr_t start, uintptr_t end, const void* pat, size_t n, size_t align, int* hits) {
    uintptr_t found = 0;
    *hits = 0;
    MEMORY_BASIC_INFORMATION mbi;
    for (uintptr_t p = start; p < end && VirtualQuery(reinterpret_cast<void*>(p), &mbi, sizeof(mbi));
         p = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize) {
        if (mbi.State != MEM_COMMIT || !Readable(mbi.Protect)) continue;
        const uint8_t* b = static_cast<const uint8_t*>(mbi.BaseAddress);
        size_t size = mbi.RegionSize;
        if (reinterpret_cast<uintptr_t>(b) + size > end) size = end - reinterpret_cast<uintptr_t>(b);
        for (size_t i = 0; i + n <= size; i += align)
            if (std::memcmp(b + i, pat, n) == 0) {
                found = reinterpret_cast<uintptr_t>(b + i);
                ++*hits;
            }
    }
    return found;
}

bool Locate(uintptr_t* func) {
    HMODULE exe = GetModuleHandleW(nullptr);
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exe);
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const uint8_t*>(exe) + dos->e_lfanew);
    uintptr_t start = reinterpret_cast<uintptr_t>(exe), end = start + nt->OptionalHeader.SizeOfImage;
    int hits = 0;
    uintptr_t text = FindUnique(start, end, kKeyMarkup, sizeof(kKeyMarkup), 2, &hits);
    if (hits != 1) {
        LOG_W("[Prompts] Texto da marcacao de tecla encontrado %d vezes (esperado 1); nada alterado", hits);
        return false;
    }
    uint8_t push[5] = {0x68};
    uint32_t t32 = static_cast<uint32_t>(text);
    std::memcpy(push + 1, &t32, 4);
    uintptr_t use = FindUnique(start, end, push, sizeof(push), 1, &hits);
    if (hits != 1) {
        LOG_W("[Prompts] Uso do texto de tecla encontrado %d vezes (esperado 1); nada alterado", hits);
        return false;
    }
    const size_t kMaxBack = 0x800;
    const uint8_t* base = reinterpret_cast<const uint8_t*>(use - kMaxBack);
    size_t off = prompt_rules::FuncStart(base, kMaxBack, kMaxBack);
    if (!off) {
        LOG_W("[Prompts] Inicio da funcao de tecla nao encontrado; nada alterado");
        return false;
    }
    const uint8_t* fn = base + off;
    // Primeira instrucao precisa ser "sub esp, imm32" (6 bytes, sem endereco relativo): da para copiar.
    if (fn[0] != 0x81 || fn[1] != 0xEC || fn[4] != 0 || fn[5] != 0) {
        LOG_W("[Prompts] Funcao de tecla em 0x%p comeca diferente do esperado; nada alterado", fn);
        return false;
    }
    uint32_t table = 0, count = 0;
    if (!prompt_rules::FindBindTable(fn, static_cast<size_t>(reinterpret_cast<const uint8_t*>(use) - fn), &table,
                                     &count) ||
        table < start || table + count * 8 > end) {
        LOG_W("[Prompts] Tabela de comandos nao encontrada; nada alterado");
        return false;
    }
    g_table = reinterpret_cast<const int32_t*>(static_cast<uintptr_t>(table));
    g_count = count;
    *func = reinterpret_cast<uintptr_t>(fn);
    LOG_I("[Prompts] Funcao de tecla 0x%p, tabela de comandos 0x%08X (%u comandos)", fn, table, count);
    return true;
}

bool InstallDetour(uintptr_t fn) {
    return patch::Detour("Prompts", "Funcao de marcacao de tecla", fn, 6, reinterpret_cast<void*>(&H_Markup),
                         reinterpret_cast<void**>(&o_Markup));
}

// Icones dos menus: os scripts do jogo escolhem a imagem pela plataforma ("PC" = teclas) e a interface acha o
// bitmap pelo nome numa unica funcao (nome -> recurso, com cache pelo checksum do nome). Com o controle em uso,
// o desvio troca o nome da tecla pelo do botao 360 equivalente antes da busca.
typedef void*(__cdecl* BitmapFn)(const char*);
BitmapFn o_Bitmap = nullptr;
volatile LONG g_menuSwaps = 0;

void* __cdecl H_Bitmap(const char* name) {
    if (name && (name[0] == 'u' || name[0] == 'U')) {
        const char* other = g_padActive ? prompt_rules::MenuPadImage(name) : prompt_rules::MenuKeyboardImage(name);
        if (other) {
            if (InterlockedIncrement(&g_menuSwaps) <= 6) LOG_I("[Prompts] Icone do menu %s -> %s", name, other);
            return o_Bitmap(other);
        }
    }
    return o_Bitmap(name);
}

// Inicio da funcao nome -> bitmap: push ebx; mov ebx,[esp+8]; push ebp; ... checksum do nome; busca na tabela.
const uint8_t kBitmapFind[] = {0x53, 0x8B, 0x5C, 0x24, 0x08, 0x55, 0x33, 0xED, 0x3B, 0xDD, 0x75, 0x05, 0x5D, 0x33,
                               0xC0, 0x5B, 0xC3, 0x56, 0x57, 0x8D, 0x44, 0x24, 0x14, 0x50, 0x33, 0xC0, 0x8B, 0xCB,
                               0xE8, 0,    0,    0,    0,    0x8D, 0x7C, 0x24, 0x14, 0xE8, 0,    0,    0,    0,
                               0x8B, 0xF0, 0x3B, 0xF5, 0x0F, 0x85};
const char kBitmapMask[] = "xxxxxxxxxxxxxxxxxxxxxxxxxxxxx????xxxxx????xxxxxx";

void HookMenuIcons() {
    HMODULE exe = GetModuleHandleW(nullptr);
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exe);
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const uint8_t*>(exe) + dos->e_lfanew);
    uintptr_t start = reinterpret_cast<uintptr_t>(exe), end = start + nt->OptionalHeader.SizeOfImage;
    size_t n = sizeof(kBitmapFind);
    uintptr_t fn = 0;
    int hits = 0;
    MEMORY_BASIC_INFORMATION mbi;
    for (uintptr_t p = start; p < end && VirtualQuery(reinterpret_cast<void*>(p), &mbi, sizeof(mbi));
         p = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize) {
        if (mbi.State != MEM_COMMIT || !(mbi.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE))) continue;
        const uint8_t* b = static_cast<const uint8_t*>(mbi.BaseAddress);
        for (size_t i = 0; i + n <= mbi.RegionSize; ++i)
            if (loose_rules::MatchAt(b + i, kBitmapFind, kBitmapMask, n)) fn = reinterpret_cast<uintptr_t>(b + i), ++hits;
    }
    if (hits != 1) {
        LOG_W("[Prompts] Funcao de bitmap por nome encontrada %d vezes (esperado 1); icones dos menus ficam no teclado",
              hits);
        return;
    }
    // Primeiros 6 bytes: push ebx; mov ebx,[esp+8]; push ebp (sem endereco relativo).
    if (!patch::Detour("Prompts", "Bitmap por nome (icones dos menus)", fn, 6, reinterpret_cast<void*>(&H_Bitmap),
                       reinterpret_cast<void**>(&o_Bitmap)))
        return;
    LOG_I("[Prompts] Icones dos menus: funcao de bitmap por nome em 0x%08X desviada", static_cast<unsigned>(fn));
}

// Modo automatico: o ultimo dispositivo usado decide. Teclado e mouse: o que o DirectInput do jogo recebeu
// (kbm_watch); GetLastInputInfo so como reserva, porque avanca sozinho em alguns PCs. Controle: XInput do sistema.
typedef DWORD(WINAPI* XInputGetStateFn)(DWORD, void*);
struct XState {
    DWORD packet;
    WORD buttons;
    BYTE lt, rt;
    SHORT lx, ly, rx, ry;
};

bool PadMoving(const XState& s) {
    const int dz = 9000;
    return s.buttons != 0 || s.lt > 40 || s.rt > 40 || s.lx > dz || s.lx < -dz || s.ly > dz || s.ly < -dz ||
           s.rx > dz || s.rx < -dz || s.ry > dz || s.ry < -dz;
}

// Decide entre teclado e controle (o ultimo usado de verdade vence) e avisa os dois desvios por g_padActive.
DWORD WINAPI ModeThread(void*) {
    HMODULE xi = LoadLibraryW(L"xinput1_4.dll");
    if (!xi) xi = LoadLibraryW(L"xinput9_1_0.dll");
    auto get = xi ? reinterpret_cast<XInputGetStateFn>(GetProcAddress(xi, "XInputGetState")) : nullptr;
    if (!get) {
        LOG_W("[Prompts] XInput nao disponivel; modo automatico fica no teclado (use Mode=pad)");
        return 0;
    }
    DWORD lastPad = 0, lastKbm = 0, lastSys = 0;
    long phantom = 0;
    bool pad = false;
    for (;;) {
        DWORD now = GetTickCount();
        for (DWORD i = 0; i < 4; ++i) {
            XState s = {};
            if (get(i, &s) == ERROR_SUCCESS && PadMoving(s)) lastPad = now;
        }
        LASTINPUTINFO li = {sizeof(li), 0};
        DWORD sys = GetLastInputInfo(&li) ? li.dwTime : 0;
        if (kbm_watch::Seen()) {
            lastKbm = kbm_watch::LastActivity();
            // Diagnostico: o Windows diz que houve teclado/mouse, mas o jogo nao recebeu nada.
            if (sys != lastSys && now - lastKbm > 1000 && ++phantom % 200 == 1)
                LOG_I("[Prompts] Windows acusou teclado/mouse sem uso real no jogo (%ld vezes); ignorado", phantom);
        } else {
            lastKbm = sys;
        }
        lastSys = sys;
        if (g_mode != 0) {  // Mode=pad ou desligado pelo ini recarregado
            Sleep(200);
            continue;
        }
        bool want = prompt_rules::PadWins(lastPad, lastKbm, 1000);
        if (want != pad) {
            pad = want;
            InterlockedExchange(&g_padActive, pad ? 1 : 0);
            LOG_I("[Prompts] Prompts agora mostram %s", pad ? "botoes do controle" : "teclas do teclado");
        }
        Sleep(100);
    }
}

}  // namespace

void Configure(bool enabled, int mode, const char* buttons) {
    int n = prompt_rules::ParseOverrides(buttons ? buttons : "", g_over, 128);
    if (n < 0) {
        LOG_W("[Prompts] Buttons=%s invalido (use comando:botao, ex.: 14:B); ignorado", buttons);
        prompt_rules::ParseOverrides("", g_over, 128);
    } else if (n > 0) {
        LOG_I("[Prompts] %d troca(s) manual(is) de botao: %s", n, buttons);
    }
    g_enabled = enabled && mode != 2;
    g_mode = mode;
}

volatile LONG g_threadStarted = 0;
volatile LONG g_hooked = 0;

static void StartModeThread() {
    if (InterlockedExchange(&g_threadStarted, 1)) return;
    HANDLE t = CreateThread(nullptr, 0, ModeThread, nullptr, 0, nullptr);
    if (t) {
        SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL);
        CloseHandle(t);
    }
}

bool Reload(bool enabled, int mode, const char* buttons) {
    if (!g_hooked) return !(enabled && mode != 2);
    int over[128];
    int n = prompt_rules::ParseOverrides(buttons ? buttons : "", over, 128);
    if (n < 0) {
        LOG_W("[Prompts] Buttons=%s invalido; trocas manuais mantidas", buttons);
    } else {
        for (int i = 0; i < 128; ++i) g_over[i] = over[i];
    }
    if (!enabled) mode = 2;
    g_mode = mode;
    if (mode == 1) InterlockedExchange(&g_padActive, 1);
    if (mode == 2) InterlockedExchange(&g_padActive, 0);
    if (mode == 0) StartModeThread();
    LOG_I("[Prompts] Valores do ini aplicados ao vivo: modo %s, %d troca(s) manual(is)",
          mode == 0 ? "automatico" : mode == 1 ? "controle" : "desligado", n < 0 ? 0 : n);
    return true;
}

void Start() {
    if (!g_enabled) return;
    uintptr_t fn = 0;
    if (!Locate(&fn)) return;
    if (!InstallDetour(fn)) {
        LOG_E("[Prompts] Nao foi possivel instalar o desvio na funcao de tecla");
        return;
    }
    g_hooked = 1;
    HookMenuIcons();
    if (g_mode == 1) {
        g_padActive = 1;
        LOG_I("[Prompts] Botoes do controle sempre (Mode=pad)");
        return;
    }
    LOG_I("[Prompts] Modo automatico: controle ou teclado, o ultimo usado");
    StartModeThread();
}

}  // namespace prompt_fix
}  // namespace sr2fix
