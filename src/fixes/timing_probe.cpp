#include "fixes/timing_probe.h"

#include <intrin.h>

#include <cstring>

#include "core/log.h"
#include "fixes/qpc_math.h"
#include "hooks/iat.h"

namespace sr2fix {
namespace timing_probe {
namespace {

// ---------------------------------------------------------------- contadores sem lock

struct CallerTable {
    static const int N = 96;
    volatile LONG addr[N];
    volatile LONG count[N];
    LONG lastCount[N];      // so a thread de relatorio usa
    volatile LONG total;
    LONG lastTotal;
    volatile LONG overflow;

    void Add(void* ret) {
        InterlockedIncrement(&total);
        LONG a = static_cast<LONG>(reinterpret_cast<ULONG_PTR>(ret));
        for (int i = 0; i < N; ++i) {
            LONG cur = addr[i];
            if (cur == a) { InterlockedIncrement(&count[i]); return; }
            if (cur == 0) {
                LONG prev = InterlockedCompareExchange(&addr[i], a, 0);
                if (prev == 0 || prev == a) { InterlockedIncrement(&count[i]); return; }
            }
        }
        InterlockedIncrement(&overflow);
    }
};

enum Api { kQpc, kQpf, kTick, kTick64, kTimeGetTime, kSleep, kSleepEx, kSysTimeFt, kApiCount };
const char* kApiNames[kApiCount] = {"QueryPerformanceCounter", "QueryPerformanceFrequency", "GetTickCount",
                                    "GetTickCount64", "timeGetTime", "Sleep", "SleepEx", "GetSystemTimeAsFileTime"};
CallerTable g_tables[kApiCount];

// Sleep: histograma do tempo pedido
enum { kS0, kS1, kS2to5, kS6to16, kS17to100, kSMore, kSleepBuckets };
const char* kSleepNames[kSleepBuckets] = {"0", "1", "2-5", "6-16", "17-100", ">100"};
volatile LONG g_sleepHist[kSleepBuckets];
LONG g_sleepHistLast[kSleepBuckets];
volatile LONG g_qpfLogged = 0;

volatile LONG g_frames = 0;
LONG g_framesLast = 0;
// frame time: guardado pelo hook de Present (uma thread so: a de render)
LARGE_INTEGER g_lastPresent{};
double g_ftMin = 1e9, g_ftMax = 0, g_ftSum = 0;
LONG g_ftOver33 = 0, g_ftOver50 = 0, g_ftOver100 = 0, g_ftCount = 0;
CRITICAL_SECTION g_ftLock;
LARGE_INTEGER g_freq{};

// Originais
BOOL(WINAPI* o_QPC)(LARGE_INTEGER*) = nullptr;
BOOL(WINAPI* o_QPF)(LARGE_INTEGER*) = nullptr;
DWORD(WINAPI* o_Tick)() = nullptr;
ULONGLONG(WINAPI* o_Tick64)() = nullptr;
DWORD(WINAPI* o_timeGetTime)() = nullptr;
void(WINAPI* o_Sleep)(DWORD) = nullptr;
DWORD(WINAPI* o_SleepEx)(DWORD, BOOL) = nullptr;
void(WINAPI* o_SysTimeFt)(LPFILETIME) = nullptr;
FARPROC(WINAPI* o_GetProcAddress)(HMODULE, LPCSTR) = nullptr;

void CountSleep(DWORD ms) {
    int b = ms == 0 ? kS0 : ms == 1 ? kS1 : ms <= 5 ? kS2to5 : ms <= 16 ? kS6to16 : ms <= 100 ? kS17to100 : kSMore;
    InterlockedIncrement(&g_sleepHist[b]);
}

bool g_normalize = false;  // [Timing] Enabled=1 e frequencia real nao multipla de 1 MHz
LARGE_INTEGER g_qpcBase{};

BOOL WINAPI H_QPC(LARGE_INTEGER* v) {
    g_tables[kQpc].Add(_ReturnAddress());
    BOOL r = o_QPC(v);
    if (g_normalize && r && v) v->QuadPart = qpc_math::Scale(v->QuadPart, g_qpcBase.QuadPart, g_freq.QuadPart);
    return r;
}
BOOL WINAPI H_QPF(LARGE_INTEGER* v) {
    g_tables[kQpf].Add(_ReturnAddress());
    BOOL r = o_QPF(v);
    if (g_normalize && r && v) v->QuadPart = qpc_math::kTargetFreq;
    if (InterlockedCompareExchange(&g_qpfLogged, 1, 0) == 0 && v)
        LOG_I("[Timing] Jogo leu QueryPerformanceFrequency = %lld Hz (chamador 0x%p)", v->QuadPart, _ReturnAddress());
    return r;
}
DWORD WINAPI H_Tick() { g_tables[kTick].Add(_ReturnAddress()); return o_Tick(); }
ULONGLONG WINAPI H_Tick64() { g_tables[kTick64].Add(_ReturnAddress()); return o_Tick64(); }
DWORD WINAPI H_timeGetTime() { g_tables[kTimeGetTime].Add(_ReturnAddress()); return o_timeGetTime(); }
void WINAPI H_Sleep(DWORD ms) { g_tables[kSleep].Add(_ReturnAddress()); CountSleep(ms); o_Sleep(ms); }
DWORD WINAPI H_SleepEx(DWORD ms, BOOL a) { g_tables[kSleepEx].Add(_ReturnAddress()); CountSleep(ms); return o_SleepEx(ms, a); }
void WINAPI H_SysTimeFt(LPFILETIME ft) { g_tables[kSysTimeFt].Add(_ReturnAddress()); o_SysTimeFt(ft); }

// GetProcAddress: registra os nomes resolvidos em tempo de execucao e devolve os nossos
// wrappers para as funcoes de tempo (assim tambem medimos o que o jogo busca dinamicamente).
volatile LONG g_gpaLogged = 0;
FARPROC WINAPI H_GetProcAddress(HMODULE mod, LPCSTR name) {
    FARPROC real = o_GetProcAddress(mod, name);
    if (!real || reinterpret_cast<ULONG_PTR>(name) <= 0xFFFF) return real;
    if (InterlockedIncrement(&g_gpaLogged) <= 300) {
        wchar_t path[MAX_PATH] = L"?";
        GetModuleFileNameW(mod, path, MAX_PATH);
        const wchar_t* base = wcsrchr(path, L'\\');
        LOG_D("[Timing] GetProcAddress(%ls, %s) chamado de 0x%p", base ? base + 1 : path, name, _ReturnAddress());
    }
    struct { const char* n; void* hook; void** orig; } map[] = {
        {"QueryPerformanceCounter", reinterpret_cast<void*>(&H_QPC), reinterpret_cast<void**>(&o_QPC)},
        {"QueryPerformanceFrequency", reinterpret_cast<void*>(&H_QPF), reinterpret_cast<void**>(&o_QPF)},
        {"GetTickCount", reinterpret_cast<void*>(&H_Tick), reinterpret_cast<void**>(&o_Tick)},
        {"timeGetTime", reinterpret_cast<void*>(&H_timeGetTime), reinterpret_cast<void**>(&o_timeGetTime)},
        {"Sleep", reinterpret_cast<void*>(&H_Sleep), reinterpret_cast<void**>(&o_Sleep)},
    };
    for (auto& m : map) {
        if (std::strcmp(name, m.n) == 0) {
            if (!*m.orig) *m.orig = reinterpret_cast<void*>(real);
            LOG_I("[Timing] %s resolvido via GetProcAddress (chamador 0x%p): medido pelo wrapper", name, _ReturnAddress());
            return reinterpret_cast<FARPROC>(m.hook);
        }
    }
    return real;
}

// Roda dentro do DllMain, onde LoadLibrary e proibido: usa so modulos ja carregados (kernel32 sempre esta).
void Fill(void** orig, const wchar_t* dll, const char* name) {
    HMODULE m = GetModuleHandleW(dll);
    if (!*orig && m) *orig = reinterpret_cast<void*>(GetProcAddress(m, name));
}

// Desvia na IAT de um modulo todas as funcoes de tempo que ele importa.
void HookModule(HMODULE m, const char* tag) {
    struct { const char* dll; const char* fn; void* hook; void** orig; } hooks[] = {
        {"KERNEL32.dll", "QueryPerformanceCounter", reinterpret_cast<void*>(&H_QPC), reinterpret_cast<void**>(&o_QPC)},
        {"KERNEL32.dll", "QueryPerformanceFrequency", reinterpret_cast<void*>(&H_QPF), reinterpret_cast<void**>(&o_QPF)},
        {"KERNEL32.dll", "GetTickCount", reinterpret_cast<void*>(&H_Tick), reinterpret_cast<void**>(&o_Tick)},
        {"KERNEL32.dll", "GetTickCount64", reinterpret_cast<void*>(&H_Tick64), reinterpret_cast<void**>(&o_Tick64)},
        {"WINMM.dll", "timeGetTime", reinterpret_cast<void*>(&H_timeGetTime), reinterpret_cast<void**>(&o_timeGetTime)},
        {"KERNEL32.dll", "Sleep", reinterpret_cast<void*>(&H_Sleep), reinterpret_cast<void**>(&o_Sleep)},
        {"KERNEL32.dll", "SleepEx", reinterpret_cast<void*>(&H_SleepEx), reinterpret_cast<void**>(&o_SleepEx)},
        {"KERNEL32.dll", "GetSystemTimeAsFileTime", reinterpret_cast<void*>(&H_SysTimeFt), reinterpret_cast<void**>(&o_SysTimeFt)},
        {"KERNEL32.dll", "GetProcAddress", reinterpret_cast<void*>(&H_GetProcAddress), reinterpret_cast<void**>(&o_GetProcAddress)},
    };
    char applied[512] = "";
    for (auto& h : hooks) {
        void* orig = nullptr;
        if (HookIat(m, h.dll, h.fn, h.hook, &orig)) {
            if (!*h.orig && orig != h.hook) *h.orig = orig;
            strcat_s(applied, " ");
            strcat_s(applied, h.fn);
        }
    }
    LOG_I("[Timing] Hooks de medicao em %s:%s", tag, applied[0] ? applied : " nenhum import de tempo");
}

// ---------------------------------------------------------------- varredura de instrucoes

void ScanText() {
    auto base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    auto nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    auto sec = IMAGE_FIRST_SECTION(nt);
    for (WORD s = 0; s < nt->FileHeader.NumberOfSections; ++s) {
        if (std::memcmp(sec[s].Name, ".text", 5) != 0) continue;
        BYTE* p = base + sec[s].VirtualAddress;
        DWORD size = sec[s].Misc.VirtualSize;
        int rdtsc = 0, cpuid = 0;
        for (DWORD i = 0; i + 1 < size; ++i) {
            if (p[i] != 0x0F) continue;
            bool isRdtsc = p[i + 1] == 0x31, isCpuid = p[i + 1] == 0xA2;
            if (!isRdtsc && !isCpuid) continue;
            int& n = isRdtsc ? rdtsc : cpuid;
            ++n;
            if (n <= 40) {
                char ctx[3 * 24 + 1] = "";
                DWORD from = i >= 8 ? i - 8 : 0;
                for (DWORD k = from; k < i + 16 && k < size; ++k) {
                    char b[4];
                    sprintf_s(b, k == i ? "[%02X" : (k == i + 1 ? "%02X]" : " %02X"), p[k]);
                    strcat_s(ctx, b);
                }
                LOG_I("[Timing] candidato %s em sr2_pc.exe+0x%06lX: %s", isRdtsc ? "rdtsc" : "cpuid",
                      static_cast<unsigned long>(sec[s].VirtualAddress + i), ctx);
            }
        }
        LOG_I("[Timing] .text (%lu bytes, ja decifrado): %d ocorrencias de 0F 31 (rdtsc) e %d de 0F A2 (cpuid). "
              "Ocorrencias podem ser falsos positivos no meio de outras instrucoes.", size, rdtsc, cpuid);
    }
}

// ---------------------------------------------------------------- relatorio

int g_interval = 10;

void ReportCallers(CallerTable& t, const char* name, double secs) {
    LONG total = t.total, delta = total - t.lastTotal;
    t.lastTotal = total;
    if (!delta) return;
    // top 5 chamadores do intervalo
    int idx[5] = {-1, -1, -1, -1, -1};
    LONG d[CallerTable::N];
    for (int i = 0; i < CallerTable::N; ++i) {
        LONG c = t.count[i];
        d[i] = c - t.lastCount[i];
        t.lastCount[i] = c;
    }
    for (int k = 0; k < 5; ++k) {
        int best = -1;
        for (int i = 0; i < CallerTable::N; ++i) {
            if (!t.addr[i] || d[i] <= 0) continue;
            bool used = false;
            for (int j = 0; j < k; ++j) used |= idx[j] == i;
            if (!used && (best < 0 || d[i] > d[best])) best = i;
        }
        idx[k] = best;
    }
    char top[400] = "";
    for (int k = 0; k < 5 && idx[k] >= 0; ++k) {
        char one[80];
        sprintf_s(one, " 0x%08lX x%ld;", static_cast<unsigned long>(t.addr[idx[k]]), d[idx[k]]);
        strcat_s(top, one);
    }
    LOG_I("[Timing]   %-26s %8ld chamadas (%9.1f/s) principais chamadores:%s%s", name, delta, delta / secs, top,
          t.overflow ? " (tabela cheia)" : "");
}

DWORD WINAPI ReportThread(LPVOID) {
    LARGE_INTEGER last;
    QueryPerformanceCounter(&last);
    for (;;) {
        Sleep(static_cast<DWORD>(g_interval) * 1000);
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        double secs = double(now.QuadPart - last.QuadPart) / double(g_freq.QuadPart);
        last = now;
        LONG frames = g_frames, df = frames - g_framesLast;
        g_framesLast = frames;
        EnterCriticalSection(&g_ftLock);
        double ftAvg = g_ftCount ? g_ftSum / g_ftCount : 0, ftMin = g_ftCount ? g_ftMin : 0, ftMax = g_ftMax;
        LONG o33 = g_ftOver33, o50 = g_ftOver50, o100 = g_ftOver100;
        g_ftMin = 1e9; g_ftMax = 0; g_ftSum = 0; g_ftCount = 0; g_ftOver33 = g_ftOver50 = g_ftOver100 = 0;
        LeaveCriticalSection(&g_ftLock);
        LOG_I("[Timing] --- intervalo de %.2f s reais: %ld quadros (%.1f FPS); frame time media %.2f ms, min %.2f, max %.2f; "
              ">33ms %ld, >50ms %ld, >100ms %ld",
              secs, df, df / secs, ftAvg, ftMin, ftMax, o33, o50, o100);
        for (int a = 0; a < kApiCount; ++a) ReportCallers(g_tables[a], kApiNames[a], secs);
        char hist[200] = "";
        for (int b = 0; b < kSleepBuckets; ++b) {
            LONG c = g_sleepHist[b], d = c - g_sleepHistLast[b];
            g_sleepHistLast[b] = c;
            if (!d) continue;
            char one[40];
            sprintf_s(one, " %sms:%ld", kSleepNames[b], d);
            strcat_s(hist, one);
        }
        if (hist[0]) LOG_I("[Timing]   Sleep pedido (ms:quantidade):%s", hist);
    }
}

}  // namespace

void InstallHooks(bool fixClock) {
    InitializeCriticalSection(&g_ftLock);
    QueryPerformanceFrequency(&g_freq);
    QueryPerformanceCounter(&g_qpcBase);
    if (fixClock) {
        g_normalize = qpc_math::NeedsNormalization(g_freq.QuadPart);
        if (g_normalize)
            LOG_I("[Timing] Correcao do relogio ATIVA: frequencia real %lld Hz faria o jogo rodar %.1f%% rapido; o jogo vera 10 MHz",
                  g_freq.QuadPart, (qpc_math::SpeedError(g_freq.QuadPart) - 1.0) * 100.0);
        else
            LOG_I("[Timing] Correcao do relogio: frequencia real %lld Hz ja e multipla de 1 MHz; nada a corrigir nesta maquina",
                  g_freq.QuadPart);
    }
    HookModule(GetModuleHandleW(nullptr), "sr2_pc.exe");
    if (HMODULE df = GetModuleHandleW(L"DFEngine.dll")) HookModule(df, "DFEngine.dll");
    // garante originais mesmo para funcoes que o exe nao importa (usadas via GetProcAddress)
    Fill(reinterpret_cast<void**>(&o_QPC), L"kernel32.dll", "QueryPerformanceCounter");
    Fill(reinterpret_cast<void**>(&o_QPF), L"kernel32.dll", "QueryPerformanceFrequency");
    Fill(reinterpret_cast<void**>(&o_Tick), L"kernel32.dll", "GetTickCount");
    Fill(reinterpret_cast<void**>(&o_Sleep), L"kernel32.dll", "Sleep");
}

void StartReporting(int intervalSec) {
    g_interval = intervalSec;
    ScanText();
    HANDLE th = CreateThread(nullptr, 0, ReportThread, nullptr, 0, nullptr);
    if (th) CloseHandle(th);
    LOG_I("[Timing] Relatorio a cada %d s ativo", intervalSec);
}

void OnFramePresented() {
    InterlockedIncrement(&g_frames);
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    EnterCriticalSection(&g_ftLock);
    if (g_lastPresent.QuadPart) {
        double ms = double(now.QuadPart - g_lastPresent.QuadPart) * 1000.0 / double(g_freq.QuadPart);
        g_ftSum += ms;
        ++g_ftCount;
        if (ms < g_ftMin) g_ftMin = ms;
        if (ms > g_ftMax) g_ftMax = ms;
        if (ms > 33.4) ++g_ftOver33;
        if (ms > 50) ++g_ftOver50;
        if (ms > 100) ++g_ftOver100;
    }
    g_lastPresent = now;
    LeaveCriticalSection(&g_ftLock);
}

void LogTotals() {
    for (int a = 0; a < kApiCount; ++a)
        if (g_tables[a].total) LOG_I("[Timing] total da sessao: %s = %ld chamadas", kApiNames[a], g_tables[a].total);
    LOG_I("[Timing] total da sessao: %ld quadros", g_frames);
}

}  // namespace timing_probe
}  // namespace sr2fix
