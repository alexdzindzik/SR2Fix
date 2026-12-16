#include "fixes/perf_fix.h"

#include <windows.h>

#include <cstdint>
#include <cstring>

#include "core/log.h"
#include "core/patch.h"
#include "fixes/loose_rules.h"

namespace sr2fix {
namespace perf_fix {
namespace {

typedef void(WINAPI* SleepFn)(DWORD);
SleepFn g_sleep = nullptr;  // o Sleep que o jogo chamaria (pela IAT dele)

volatile LONG g_removeGameSleep = 0;
volatile LONG g_bgFull = 0;
bool g_framePatched = false, g_bgPatched = false, g_syncPatched = false, g_workPatched = false;
volatile LONG g_skipped = 0;

// Sleep que o jogo faz depois de cada quadro. O ritmo ja e dado pelo nosso limitador; aqui a pausa some.
void WINAPI FrameSleep(DWORD ms) {
    if (!g_removeGameSleep) {
        g_sleep(ms);
        return;
    }
    if (ms > 0 && InterlockedIncrement(&g_skipped) == 1)
        LOG_I("[Perf] Primeira pausa do jogo depois do quadro evitada (%lu ms)", ms);
}

// Sem foco o laco do jogo dorme 50 ms por volta (fica em ~17 FPS). Com BackgroundFullSpeed=1 nao dorme.
void WINAPI BackgroundSleep(DWORD ms) {
    if (!g_bgFull) g_sleep(ms);
}

// Espera do jogo pela thread de render: "enquanto [lido] < [pedido]: Sleep(1)". Com FastSync=1 a espera e fina:
// confere a condicao em volta curta (cedendo a CPU) por ate 2 ms e devolve ao laco do jogo, que confere de novo.
volatile LONG g_fastSync = 0;
const volatile uint32_t* g_syncDone = nullptr;  // enderecos lidos do proprio codigo achado por AOB
const volatile uint32_t* g_syncWant = nullptr;
LARGE_INTEGER g_freq;
volatile LONG g_syncCalls = 0;
volatile LONG64 g_syncTicks = 0;

// Espera ate cond() ficar falsa: volta curta por 0,3 ms, depois passos de 0,5 ms com timer de alta resolucao; no
// maximo 2 ms por chamada (o laco do jogo confere de novo e chama outra vez).
template <class Cond>
void HybridWait(Cond cond, LONGLONG spinUs, LONGLONG stepUs) {
    static thread_local HANDLE timer =
        CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    LARGE_INTEGER t0, t;
    QueryPerformanceCounter(&t0);
    const LONGLONG spin = g_freq.QuadPart * spinUs / 1000000, cap = g_freq.QuadPart / 500;
    for (int i = 1; cond(); ++i) {
        YieldProcessor();
        if ((i & 31) != 0) continue;
        QueryPerformanceCounter(&t);
        LONGLONG el = t.QuadPart - t0.QuadPart;
        if (el > cap) break;
        if (el > spin) {
            LARGE_INTEGER due;
            due.QuadPart = -stepUs * 10;
            if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE))
                WaitForSingleObject(timer, 5);
            else
                SwitchToThread();
        }
    }
}

// Threads de trabalho (jobs) do jogo: "enquanto a fila esta vazia: Sleep(1)". Com FastWorkers=1 pegam o proximo job
// em ate ~0,5 ms em vez de 1-2 ms.
volatile LONG g_fastWorkers = 0;
const volatile uint32_t* g_jobCount = nullptr;
LONGLONG g_workStepUs = 500;  // 1 ms: mesma CPU do original e quase sem ganho; 0,5 ms: +~25% de um nucleo, 1% low bem melhor
void WINAPI WorkerWait(DWORD ms) {
    if (!g_fastWorkers || !g_jobCount) {
        g_sleep(ms);
        return;
    }
    HybridWait([] { return *g_jobCount == 0; }, 0, g_workStepUs);  // sem volta curta: varias threads ociosas gastariam CPU
}

// Espera da thread do jogo pelo render, medida nos dois modos para o Reporter comparar.
void WINAPI SyncWait(DWORD ms) {
    LARGE_INTEGER t0, t;
    QueryPerformanceCounter(&t0);
    if (!g_fastSync || !g_syncDone) {
        g_sleep(ms);
    } else {
        HybridWait([] { return *g_syncDone < *g_syncWant; }, 300, 500);
    }
    QueryPerformanceCounter(&t);
    InterlockedIncrement(&g_syncCalls);
    InterlockedAdd64(&g_syncTicks, t.QuadPart - t0.QuadPart);
}

DWORD WINAPI Reporter(void*) {
    for (;;) {
        Sleep(5000);
        LONG n = InterlockedExchange(&g_syncCalls, 0);
        LONG64 tk = InterlockedExchange64(&g_syncTicks, 0);
        if (n) LOG_I("[Perf] Jogo esperando o render 5 s: %ld vezes, %.1f ms (FastSync=%ld)", n, tk * 1000.0 / g_freq.QuadPart, g_fastSync);
    }
}

struct Site {
    const char* name;
    const uint8_t* pat;
    const char* mask;
    size_t len;
    size_t callOff;  // onde esta o FF 15 [Sleep]
    void* fn;
};

// fld [ebp-0x77c]; call _ftol; push eax; call [Sleep]; jmp +0x25; fld [10.0]; fcomp [ebp-0x778]
const uint8_t kFramePat[] = {0xD9, 0x85, 0x84, 0xF8, 0xFF, 0xFF, 0xE8, 0,    0,    0,    0,    0x50, 0xFF, 0x15, 0,    0,
                             0,    0,    0xEB, 0x25, 0xDD, 0x05, 0,    0,    0,    0,    0xDC, 0x9D, 0x88, 0xF8, 0xFF, 0xFF};
const char kFrameMask[] = "xxxxxxx????xxx????xxxx????xxxxxx";
// Mesmo laco, outro ramo: com o FPS entre 10 e 35 o jogo dorme 30 ms fixos (push 0x1E; call [Sleep]; jmp +8;
// push 0; call [Sleep]). Isso prende o menu em ~28 FPS: abaixo de 35 dorme 30 ms e continua abaixo de 35.
const uint8_t kMenuPat[] = {0x6A, 0x1E, 0xFF, 0x15, 0, 0, 0, 0, 0xEB, 0x08, 0x6A, 0x00, 0xFF, 0x15};
const char kMenuMask[] = "xxxx????xxxxxx";
// Laco do menu principal (desenha um quadro por volta): sub [esp+30],1; je; push 0x1E; call [Sleep]. Outros 30 ms
// fixos por quadro -> menu em ~32 FPS mesmo sem o ramo acima.
const uint8_t kMenuLoopPat[] = {0x83, 0x6C, 0x24, 0x30, 0x01, 0x74, 0x0D, 0x6A, 0x1E, 0xFF, 0x15};
const char kMenuLoopMask[] = "xxxxxxxxxxx";
// mov eax,[lido]; cmp eax,[pedido]; push esi; jae; mov esi,[Sleep]; push 1; call esi
const uint8_t kSyncAPat[] = {0xA1, 0, 0, 0, 0, 0x3B, 0x05, 0, 0, 0, 0, 0x56, 0x73, 0x18, 0x8B, 0x35, 0, 0, 0, 0, 0x6A, 0x01, 0xFF, 0xD6};
const char kSyncAMask[] = "x????xx????xxxxx????xxxx";
// mov eax,[lido]; push esi; xor esi,esi; cmp eax,[pedido]; jae; push edi; mov edi,[Sleep]; cmp esi,1000
const uint8_t kSyncBPat[] = {0xA1, 0, 0, 0, 0, 0x56, 0x33, 0xF6, 0x3B, 0x05, 0, 0, 0, 0, 0x73, 0x25,
                             0x57, 0x8B, 0x3D, 0, 0, 0, 0, 0x81, 0xFE, 0xE8, 0x03, 0x00, 0x00};
const char kSyncBMask[] = "x????xxxxx????xxxxx????xxxxxx";

// push cs; call [Enter]; mov ecx,[fila]; test ecx,ecx; push cs; jne; call ebx(Leave); push 1; call [Sleep]; jmp
const uint8_t kWorkPat[] = {0x68, 0,    0,    0,    0,    0xFF, 0x15, 0,    0,    0,    0,    0x8B, 0x0D, 0,    0,    0,    0,    0x85,
                            0xC9, 0x68, 0,    0,    0,    0,    0x75, 0x0C, 0xFF, 0xD3, 0x6A, 0x01, 0xFF, 0x15, 0,    0,    0,    0,    0xEB, 0xDA};
const char kWorkMask[] = "x????xx????xx????xxx????xxxxxxxx????xx";

// cmp [foco],bl; jne +..; push 50; call [Sleep]; push 20h; mov [..],20h  (laco do jogo quando a janela nao tem foco)
const uint8_t kBgPat[] = {0x38, 0x1D, 0,    0,    0,    0,    0x0F, 0x85, 0,    0,    0,    0,    0x6A, 0x32, 0xFF, 0x15,
                          0,    0,    0,    0,    0x6A, 0x20, 0xC7, 0x05, 0,    0,    0,    0,    0x20, 0x00, 0x00, 0x00};
const char kBgMask[] = "xx????xx????xxxx????xxxx????xxxx";

uintptr_t Find(const Site& s, int* hits, bool missingOk = false) {
    return patch::FindUnique("Perf", s.name, s.pat, s.mask, s.len, hits, missingOk);
}

// Troca "call [Sleep]" (6 bytes) por "call fn; nop". Instala sempre: com a opcao desligada fn so repassa.
bool Patch(const Site& s) {
    uintptr_t at = Find(s, nullptr);
    if (!at) return false;
    uint8_t* call = reinterpret_cast<uint8_t*>(at + s.callOff);
    uint32_t iat = 0;
    std::memcpy(&iat, call + 2, 4);
    SleepFn real = *reinterpret_cast<SleepFn*>(static_cast<uintptr_t>(iat));
    if (!g_sleep) g_sleep = real;
    uint8_t patch[6] = {0xE8, 0, 0, 0, 0, 0x90};
    int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(s.fn) - (reinterpret_cast<uintptr_t>(call) + 5));
    std::memcpy(patch + 1, &rel, 4);
    return patch::Write("Perf", s.name, reinterpret_cast<uintptr_t>(call), patch, sizeof(patch));
}

// Troca "mov reg,[Sleep]" (6 bytes) por "mov reg,fn; nop" no codigo achado. regOp = 0xBE (esi) ou 0xBF (edi).
bool PatchMovSleep(const char* name, const uint8_t* pat, const char* mask, size_t len, size_t movOff, uint8_t regOp,
                   uintptr_t* match) {
    Site s{name, pat, mask, len, 0, nullptr};
    uintptr_t at = Find(s, nullptr);
    if (!at) return false;
    uint8_t* mov = reinterpret_cast<uint8_t*>(at + movOff);
    uint32_t iat = 0;
    std::memcpy(&iat, mov + 2, 4);
    if (!g_sleep) g_sleep = *reinterpret_cast<SleepFn*>(static_cast<uintptr_t>(iat));
    uint8_t patch[6] = {regOp, 0, 0, 0, 0, 0x90};
    uint32_t fn = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&SyncWait));
    std::memcpy(patch + 1, &fn, 4);
    if (!patch::Write("Perf", name, reinterpret_cast<uintptr_t>(mov), patch, sizeof(patch))) return false;
    *match = at;
    return true;
}

void Apply(const Settings& s) {
    InterlockedExchange(&g_fastSync, s.fastSync ? 1 : 0);
    InterlockedExchange(&g_fastWorkers, s.fastWorkers ? 1 : 0);
    InterlockedExchange(&g_removeGameSleep, s.removeGameSleep ? 1 : 0);
    InterlockedExchange(&g_bgFull, s.backgroundFullSpeed ? 1 : 0);
}

}  // namespace

void Configure(const Settings& s) { Apply(s); }

void Start() {
    g_framePatched = Patch({"Pausa depois do quadro", kFramePat, kFrameMask, sizeof(kFramePat), 12,
                            reinterpret_cast<void*>(&FrameSleep)});
    Patch({"Pausa de 30 ms com FPS abaixo de 35 (menu)", kMenuPat, kMenuMask, sizeof(kMenuPat), 2,
           reinterpret_cast<void*>(&FrameSleep)});
    Patch({"Pausa de 30 ms no laco do menu", kMenuLoopPat, kMenuLoopMask, sizeof(kMenuLoopPat), 9,
           reinterpret_cast<void*>(&FrameSleep)});
    g_bgPatched = Patch({"Pausa sem foco", kBgPat, kBgMask, sizeof(kBgPat), 14, reinterpret_cast<void*>(&BackgroundSleep)});
    QueryPerformanceFrequency(&g_freq);
    uintptr_t a = 0, b = 0;
    bool syncA = PatchMovSleep("Espera pelo render (A)", kSyncAPat, kSyncAMask, sizeof(kSyncAPat), 14, 0xBE, &a);
    if (syncA) {
        uint32_t done = 0, want = 0;
        std::memcpy(&done, reinterpret_cast<void*>(a + 1), 4);
        std::memcpy(&want, reinterpret_cast<void*>(a + 7), 4);
        g_syncDone = reinterpret_cast<const volatile uint32_t*>(static_cast<uintptr_t>(done));
        g_syncWant = reinterpret_cast<const volatile uint32_t*>(static_cast<uintptr_t>(want));
        // A outra espera (com limite de 1000 voltas) tem de olhar os mesmos contadores.
        bool same = false;
        int hits = 0;
        uintptr_t bb = Find(Site{"Espera pelo render (B), conferencia", kSyncBPat, kSyncBMask, sizeof(kSyncBPat), 0, nullptr}, &hits);
        if (hits == 1) {
            uint32_t d2 = 0, w2 = 0;
            std::memcpy(&d2, reinterpret_cast<void*>(bb + 1), 4);
            std::memcpy(&w2, reinterpret_cast<void*>(bb + 10), 4);
            same = d2 == done && w2 == want;
        }
        if (same) PatchMovSleep("Espera pelo render (B)", kSyncBPat, kSyncBMask, sizeof(kSyncBPat), 17, 0xBF, &b);
        CloseHandle(CreateThread(nullptr, 0, Reporter, nullptr, 0, nullptr));
    }
    g_syncPatched = syncA;
    {
        int hits = 0;
        uintptr_t w = Find(Site{"Threads de trabalho, conferencia", kWorkPat, kWorkMask, sizeof(kWorkPat), 0, nullptr}, &hits);
        if (hits == 1) {
            uint32_t q = 0;
            std::memcpy(&q, reinterpret_cast<void*>(w + 13), 4);
            g_jobCount = reinterpret_cast<const volatile uint32_t*>(static_cast<uintptr_t>(q));
        }
        g_workPatched = g_jobCount && Patch({"Threads de trabalho", kWorkPat, kWorkMask, sizeof(kWorkPat), 30,
                                             reinterpret_cast<void*>(&WorkerWait)});
    }
    // Exe da GOG: depois de cada Present ha um desvio para um laco vazio de 16,7 milhoes de voltas
    // ("mov ecx,0x1000000; nop; loop"), um atraso fixo que queima alguns ms da thread de desenho por quadro.
    // O exe da Steam nao tem. Com RemoveGameSleep=1 (ao abrir o jogo) o contador vira 1.
    if (g_removeGameSleep) {
        static const uint8_t kGogPat[] = {0x90, 0xB9, 0x00, 0x00, 0x00, 0x01, 0x90, 0xE2, 0xFD, 0x90, 0x90, 0x90, 0xE8};
        // nop; mov ecx,0x01000000; nop; loop -2; nop x3; call ...  -> o imediato (16.777.216 voltas) vira 1.
        // So existe no exe da GOG: 0 ocorrencias no da Steam e normal.
        Site gog{"Laco de atraso do exe da GOG depois do quadro (16777216 voltas -> 1)", kGogPat, "xxxxxxxxxxxxx", sizeof(kGogPat), 0,
                 nullptr};
        if (uintptr_t at = Find(gog, nullptr, true)) {
            const uint8_t one[4] = {1, 0, 0, 0};
            patch::Write("Perf", gog.name, at + 2, one, sizeof(one));
        }
    }
    LOG_I("[Perf] RemoveGameSleep=%ld, BackgroundFullSpeed=%ld, FastSync=%ld, FastWorkers=%ld", g_removeGameSleep, g_bgFull,
          g_fastSync, g_fastWorkers);
}

bool Reload(const Settings& s) {
    if (s.removeGameSleep != (g_removeGameSleep != 0) || s.backgroundFullSpeed != (g_bgFull != 0) ||
        s.fastSync != (g_fastSync != 0) || s.fastWorkers != (g_fastWorkers != 0))
        LOG_I("[Perf] Agora: RemoveGameSleep=%d, BackgroundFullSpeed=%d, FastSync=%d, FastWorkers=%d",
              s.removeGameSleep ? 1 : 0, s.backgroundFullSpeed ? 1 : 0, s.fastSync ? 1 : 0, s.fastWorkers ? 1 : 0);
    Apply(s);
    return g_framePatched || g_bgPatched || g_syncPatched || g_workPatched;
}

}  // namespace perf_fix
}  // namespace sr2fix
