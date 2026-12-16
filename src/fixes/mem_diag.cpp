#include "fixes/mem_diag.h"

#include <windows.h>
#include <psapi.h>
#include <intrin.h>
#include <cstdio>
#include <winternl.h>
#include <tlhelp32.h>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "core/log.h"
#include "fixes/diag_math.h"
#include "hooks/caller.h"
#include "hooks/iat.h"
#include "util/sysinfo.h"

namespace sr2fix {
namespace mem_diag {
namespace {

bool g_enabled = false;
int g_reportSec = 30;
int g_spikeMs = 50;
int64_t g_freq = 0;

// ---- leituras de disco do jogo (contadores do quadro atual e da sessao) ----
typedef BOOL(WINAPI* ReadFileFn)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
typedef HANDLE(WINAPI* CreateFileAFn)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
ReadFileFn o_ReadFile = nullptr;
CreateFileAFn o_CreateFileA = nullptr;

volatile LONG g_frReads = 0, g_frOpens = 0, g_frAsync = 0;
volatile LONG64 g_frBytes = 0, g_frTicks = 0, g_frTicksRender = 0;
volatile LONG64 g_totReads = 0, g_totBytes = 0, g_totTicks = 0, g_totTicksRender = 0;
volatile DWORD g_renderTid = 0;

int64_t Qpc() {
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return c.QuadPart;
}

// Mede cada leitura. O tempo na thread de render fica separado, porque so ele aparece como travada na tela.
BOOL WINAPI H_ReadFile(HANDLE f, LPVOID buf, DWORD n, LPDWORD read, LPOVERLAPPED ov) {
    int64_t t0 = Qpc();
    BOOL ok = o_ReadFile(f, buf, n, read, ov);
    int64_t dt = Qpc() - t0;
    InterlockedIncrement(&g_frReads);
    if (ov) InterlockedIncrement(&g_frAsync);
    InterlockedExchangeAdd64(&g_frBytes, n);
    InterlockedExchangeAdd64(&g_frTicks, dt);
    InterlockedIncrement64(&g_totReads);
    InterlockedExchangeAdd64(&g_totBytes, n);
    InterlockedExchangeAdd64(&g_totTicks, dt);
    if (GetCurrentThreadId() == g_renderTid) {
        InterlockedExchangeAdd64(&g_frTicksRender, dt);
        InterlockedExchangeAdd64(&g_totTicksRender, dt);
    }
    return ok;
}

// Arquivos abertos pelo jogo via CreateFileA e ainda nao fechados (para achar vazamento de handles).
typedef BOOL(WINAPI* CloseHandleFn)(HANDLE);
CloseHandleFn o_CloseHandle = nullptr;
SRWLOCK g_openLock = SRWLOCK_INIT;
std::map<HANDLE, std::string>* g_open = nullptr;
volatile LONG64 g_totOpens = 0, g_totCloses = 0, g_totEvents = 0, g_totEventCloses = 0;

BOOL WINAPI H_CloseHandle(HANDLE h) {
    if (g_open) {
        AcquireSRWLockExclusive(&g_openLock);
        auto it = g_open->find(h);
        if (it != g_open->end()) {
            InterlockedIncrement64(it->second.compare(0, 6, "Event@") == 0 ? &g_totEventCloses : &g_totCloses);
            g_open->erase(it);
        }
        ReleaseSRWLockExclusive(&g_openLock);
    }
    return o_CloseHandle(h);
}

// Eventos: o jogo cria muitos e nem sempre fecha. Guarda quem criou (endereco de retorno).
typedef HANDLE(WINAPI* CreateEventAFn)(LPSECURITY_ATTRIBUTES, BOOL, BOOL, LPCSTR);
typedef HANDLE(WINAPI* CreateEventWFn)(LPSECURITY_ATTRIBUTES, BOOL, BOOL, LPCWSTR);
CreateEventAFn o_CreateEventA = nullptr;
CreateEventWFn o_CreateEventW = nullptr;


void TrackEvent(HANDLE h, void* caller) {
    if (!h || !g_open) return;
    InterlockedIncrement64(&g_totEvents);
    char tag[48];
    wsprintfA(tag, "Event@0x%p", caller);
    AcquireSRWLockExclusive(&g_openLock);
    (*g_open)[h] = tag;
    ReleaseSRWLockExclusive(&g_openLock);
}

HANDLE WINAPI H_CreateEventA(LPSECURITY_ATTRIBUTES sa, BOOL manual, BOOL init, LPCSTR name) {
    OuterCaller oc(_ReturnAddress());
    HANDLE h = o_CreateEventA(sa, manual, init, name);
    TrackEvent(h, t_gameCaller ? t_gameCaller : GameReturn(_ReturnAddress()));
    return h;
}

HANDLE WINAPI H_CreateEventW(LPSECURITY_ATTRIBUTES sa, BOOL manual, BOOL init, LPCWSTR name) {
    OuterCaller oc(_ReturnAddress());
    HANDLE h = o_CreateEventW(sa, manual, init, name);
    TrackEvent(h, t_gameCaller ? t_gameCaller : GameReturn(_ReturnAddress()));
    return h;
}

HANDLE WINAPI H_CreateFileA(LPCSTR name, DWORD a, DWORD s, LPSECURITY_ATTRIBUTES sa, DWORD c, DWORD fl, HANDLE t) {
    OuterCaller oc(_ReturnAddress());
    InterlockedIncrement(&g_frOpens);
    HANDLE h = o_CreateFileA(name, a, s, sa, c, fl, t);
    if (h != INVALID_HANDLE_VALUE && g_open) {
        InterlockedIncrement64(&g_totOpens);
        const char* base = name ? strrchr(name, '\\') : nullptr;
        AcquireSRWLockExclusive(&g_openLock);
        (*g_open)[h] = base ? base + 1 : (name ? name : "?");
        ReleaseSRWLockExclusive(&g_openLock);
    }
    LOG_D("[MemDiag] CreateFileA(%s) -> %s", name ? name : "(null)", h == INVALID_HANDLE_VALUE ? "falhou" : "ok");
    return h;
}

// ---- travadas ----
diag::SpikeDetector g_spikes;
int64_t g_lastPresent = 0;
LONG g_spikeCount = 0;
double g_worstMs = 0;
const LONG kMaxSpikeLogs = 300;

// ---- relatorio ----
struct ThreadSample {
    uint64_t cpu100ns = 0;
};
std::map<DWORD, ThreadSample> g_threads;
int64_t g_lastReport = 0;
uint64_t g_minLargestFree = ~0ull, g_maxUsed = 0, g_maxPrivate = 0;
volatile LONG g_lastAlert = 0;

typedef LONG(NTAPI* NtQueryInformationThreadFn)(HANDLE, ULONG, PVOID, ULONG, PULONG);

std::string AddrName(void* addr) {
    HMODULE mod = nullptr;
    char buf[300];
    if (addr && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   static_cast<LPCWSTR>(addr), &mod)) {
        wchar_t path[MAX_PATH];
        GetModuleFileNameW(mod, path, MAX_PATH);
        const wchar_t* base = wcsrchr(path, L'\\');
        wsprintfA(buf, "%ls+0x%lX (0x%p)", base ? base + 1 : path,
                  static_cast<unsigned long>(static_cast<char*>(addr) - reinterpret_cast<char*>(mod)), addr);
    } else {
        wsprintfA(buf, "0x%p", addr);
    }
    return buf;
}

struct VaDetail {
    uint64_t image = 0, mapped = 0, priv = 0;        // usado (commit + reservado) por tipo
    std::map<void*, uint64_t> imageByModule;          // imagens: tamanho por modulo
    std::vector<std::pair<uint64_t, void*>> bigPrivate; // maiores alocacoes privadas/mapeadas
};

diag::VaSummary ScanVa(VaDetail* d) {
    diag::VaSummary s;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    std::map<void*, uint64_t> allocs;
    for (char* p = static_cast<char*>(si.lpMinimumApplicationAddress); p < si.lpMaximumApplicationAddress;) {
        MEMORY_BASIC_INFORMATION m{};
        if (!VirtualQuery(p, &m, sizeof(m))) break;
        s.Add(m.State, m.RegionSize);
        if (d && m.State != MEM_FREE) {
            if (m.Type == MEM_IMAGE) { d->image += m.RegionSize; d->imageByModule[m.AllocationBase] += m.RegionSize; }
            else if (m.Type == MEM_MAPPED) { d->mapped += m.RegionSize; allocs[m.AllocationBase] += m.RegionSize; }
            else { d->priv += m.RegionSize; allocs[m.AllocationBase] += m.RegionSize; }
        }
        p = static_cast<char*>(m.BaseAddress) + m.RegionSize;
    }
    if (d) {
        for (auto& a : allocs) d->bigPrivate.push_back({a.second, a.first});
        std::sort(d->bigPrivate.rbegin(), d->bigPrivate.rend());
        if (d->bigPrivate.size() > 6) d->bigPrivate.resize(6);
    }
    return s;
}

void ReportThreads(double seconds) {
    static NtQueryInformationThreadFn ntq = reinterpret_cast<NtQueryInformationThreadFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread"));
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    struct Row { DWORD tid; double pct; void* start; };
    std::vector<Row> rows;
    std::map<DWORD, ThreadSample> next;
    THREADENTRY32 te{};
    te.dwSize = sizeof(te);
    DWORD pid = GetCurrentProcessId();
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid) continue;
        HANDLE t = OpenThread(THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
        if (!t) continue;
        FILETIME c, e, k, u;
        if (GetThreadTimes(t, &c, &e, &k, &u)) {
            uint64_t cpu = (static_cast<uint64_t>(k.dwHighDateTime) << 32 | k.dwLowDateTime) +
                           (static_cast<uint64_t>(u.dwHighDateTime) << 32 | u.dwLowDateTime);
            auto it = g_threads.find(te.th32ThreadID);
            uint64_t prev = it != g_threads.end() ? it->second.cpu100ns : 0;
            void* start = nullptr;
            if (ntq) ntq(t, 9 /* ThreadQuerySetWin32StartAddress */, &start, sizeof(start), nullptr);
            rows.push_back({te.th32ThreadID, diag::CpuPercent(cpu - prev, seconds), start});
            next[te.th32ThreadID].cpu100ns = cpu;
        }
        CloseHandle(t);
    }
    CloseHandle(snap);
    bool first = g_threads.empty();
    g_threads.swap(next);
    if (first) return;  // primeira amostra so serve de base
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.pct > b.pct; });
    double total = 0;
    for (const Row& r : rows) total += r.pct;
    LOG_I("[MemDiag] CPU: %u threads, total %.0f%% de um nucleo; as que mais usam:", static_cast<unsigned>(rows.size()),
          total);
    for (size_t i = 0; i < rows.size() && i < 5; ++i)
        LOG_I("[MemDiag]   thread %lu%s: %.0f%%, inicio %s", rows[i].tid, rows[i].tid == g_renderTid ? " (render)" : "",
              rows[i].pct, AddrName(rows[i].start).c_str());
}

typedef LONG(NTAPI* NtQuerySystemInformationFn)(ULONG, PVOID, ULONG, PULONG);
typedef LONG(NTAPI* NtQueryObjectFn)(HANDLE, ULONG, PVOID, ULONG, PULONG);
struct HandleEntryEx {
    PVOID object;
    ULONG_PTR pid;
    ULONG_PTR handle;
    ULONG access;
    USHORT creatorBackTrace;
    USHORT typeIndex;
    ULONG attributes;
    ULONG reserved;
};
std::map<USHORT, LONG> g_prevTypes;
std::map<USHORT, std::string> g_typeNames;

std::string TypeName(USHORT idx, HANDLE sample) {
    auto it = g_typeNames.find(idx);
    if (it != g_typeNames.end()) return it->second;
    static NtQueryObjectFn nqo =
        reinterpret_cast<NtQueryObjectFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryObject"));
    std::string name = "tipo " + std::to_string(idx);
    alignas(8) unsigned char buf[1024];
    if (nqo && nqo(sample, 2 /* ObjectTypeInformation */, buf, sizeof(buf), nullptr) >= 0) {
        auto us = reinterpret_cast<UNICODE_STRING*>(buf);  // primeiro campo de OBJECT_TYPE_INFORMATION
        name = Narrow(std::wstring(us->Buffer, us->Length / sizeof(wchar_t)));
    }
    g_typeNames[idx] = name;
    return name;
}

// Conta os handles do processo por tipo (Event, File, Thread...) e mostra o que mais cresceu.
void ReportHandleTypes() {
    static NtQuerySystemInformationFn nqsi = reinterpret_cast<NtQuerySystemInformationFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation"));
    if (!nqsi) return;
    std::vector<unsigned char> buf(4 << 20);
    ULONG need = 0;
    LONG st;
    while ((st = nqsi(64 /* SystemExtendedHandleInformation */, buf.data(), static_cast<ULONG>(buf.size()), &need)) ==
           static_cast<LONG>(0xC0000004))
        buf.resize(std::max<size_t>(buf.size() * 2, need + (1 << 20)));
    if (st < 0) return;
    ULONG_PTR count = *reinterpret_cast<ULONG_PTR*>(buf.data());
    auto entries = reinterpret_cast<HandleEntryEx*>(buf.data() + 2 * sizeof(ULONG_PTR));
    ULONG_PTR pid = GetCurrentProcessId();
    std::map<USHORT, LONG> types;
    std::map<USHORT, HANDLE> sample;
    for (ULONG_PTR i = 0; i < count; ++i) {
        if (entries[i].pid != pid) continue;
        ++types[entries[i].typeIndex];
        sample[entries[i].typeIndex] = reinterpret_cast<HANDLE>(entries[i].handle);
    }
    struct Row { LONG n, delta; USHORT idx; };
    std::vector<Row> rows;
    for (auto& t : types) rows.push_back({t.second, t.second - (g_prevTypes.count(t.first) ? g_prevTypes[t.first] : 0), t.first});
    bool first = g_prevTypes.empty();
    g_prevTypes = types;
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.n > b.n; });
    std::string line;
    for (size_t i = 0; i < rows.size() && i < 8; ++i) {
        char b[96];
        if (first) std::snprintf(b, sizeof(b), "%s%s %ld", i ? ", " : "", TypeName(rows[i].idx, sample[rows[i].idx]).c_str(), rows[i].n);
        else std::snprintf(b, sizeof(b), "%s%s %ld (%+ld)", i ? ", " : "", TypeName(rows[i].idx, sample[rows[i].idx]).c_str(), rows[i].n, rows[i].delta);
        line += b;
    }
    LOG_I("[MemDiag] Handles por tipo: %s", line.c_str());

    // arquivos do CreateFileA ainda abertos
    if (g_open) {
        std::map<std::string, int> byName;
        size_t open = 0;
        AcquireSRWLockShared(&g_openLock);
        open = g_open->size();
        for (auto& o : *g_open) ++byName[o.second];
        for (auto& o : *g_open) if (o.second.compare(0, 6, "Event@") == 0) --open;
        ReleaseSRWLockShared(&g_openLock);
        std::vector<std::pair<int, std::string>> top;
        for (auto& b : byName) top.push_back({b.second, b.first});
        std::sort(top.rbegin(), top.rend());
        std::string names;
        std::string events;
        int ev = 0;
        for (size_t i = 0; i < top.size(); ++i) {
            bool isEv = top[i].second.compare(0, 6, "Event@") == 0;
            if (isEv) {
                if (ev++ < 6) {
                    void* caller = nullptr;
                    sscanf_s(top[i].second.c_str() + 6, "%p", &caller);
                    events += (events.empty() ? "" : ", ") + AddrName(caller) + " x" + std::to_string(top[i].first);
                }
            } else if (names.size() < 200) {
                names += (names.empty() ? "" : ", ") + top[i].second + " x" + std::to_string(top[i].first);
            }
        }
        LOG_I("[MemDiag] Eventos criados pelo jogo: %lld, fechados %lld; abertos por quem criou: %s", g_totEvents,
              g_totEventCloses, events.c_str());
        LOG_I("[MemDiag] Arquivos do jogo (CreateFileA): %lld abertos, %lld fechados, %u ainda abertos: %s", g_totOpens,
              g_totCloses, static_cast<unsigned>(open), names.c_str());
    }
}

void Report() {
    int64_t now = Qpc();
    double seconds = g_lastReport ? static_cast<double>(now - g_lastReport) / g_freq : 0;
    g_lastReport = now;

    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc));
    DWORD handles = 0;
    GetProcessHandleCount(GetCurrentProcess(), &handles);
    VaDetail det;
    diag::VaSummary va = ScanVa(&det);
    g_minLargestFree = std::min(g_minLargestFree, va.largestFree);
    g_maxUsed = std::max(g_maxUsed, va.Used());
    g_maxPrivate = std::max<uint64_t>(g_maxPrivate, pmc.PrivateUsage);
    const double mb = 1024.0 * 1024.0;
    int alert = diag::VaAlert(va);
    LOG_I("[MemDiag] Memoria: privada %.0f MB, working set %.0f MB (pico %.0f MB), handles %lu; espaco de 32 bits: "
          "usado %.0f MB de %.0f (commit %.0f, reservado %.0f), livre %.0f MB em %u blocos, maior bloco livre %.0f MB%s",
          pmc.PrivateUsage / mb, pmc.WorkingSetSize / mb, pmc.PeakWorkingSetSize / mb, handles, va.Used() / mb,
          (va.Used() + va.free) / mb, va.committed / mb, va.reserved / mb, va.free / mb, va.freeBlocks, va.largestFree / mb,
          alert == 2 ? " -- CRITICO: risco de crash por falta de memoria" : alert == 1 ? " -- atencao" : "");
    {
        std::vector<std::pair<uint64_t, void*>> mods;
        for (auto& m : det.imageByModule) mods.push_back({m.second, m.first});
        std::sort(mods.rbegin(), mods.rend());
        std::string top, big;
        for (size_t i = 0; i < mods.size() && i < 5; ++i) {
            wchar_t path[MAX_PATH] = L"?";
            GetModuleFileNameW(static_cast<HMODULE>(mods[i].second), path, MAX_PATH);
            const wchar_t* base = wcsrchr(path, L'\\');
            char b[160];
            wsprintfA(b, "%s%ls %lu MB", i ? ", " : "", base ? base + 1 : path, static_cast<unsigned long>(mods[i].first >> 20));
            top += b;
        }
        for (size_t i = 0; i < det.bigPrivate.size(); ++i) {
            char b[64];
            wsprintfA(b, "%s%lu MB em 0x%p", i ? ", " : "", static_cast<unsigned long>(det.bigPrivate[i].first >> 20),
                      det.bigPrivate[i].second);
            big += b;
        }
        LOG_I("[MemDiag] Espaco por tipo: modulos %.0f MB, arquivos mapeados %.0f MB, alocacoes %.0f MB. Maiores modulos: %s. "
              "Maiores alocacoes: %s",
              det.image / mb, det.mapped / mb, det.priv / mb, top.c_str(), big.c_str());
    }
    if (alert > g_lastAlert)
        LOG_W("[MemDiag] Espaco de enderecamento %s (maior bloco livre %.0f MB)", alert == 2 ? "quase esgotado" : "apertando",
              va.largestFree / mb);
    g_lastAlert = alert;
    if (seconds > 0) {
        LOG_I("[MemDiag] Disco no periodo: total da sessao %lld leituras, %.1f MB, %.0f ms em ReadFile (%.0f ms na thread de render)",
              g_totReads, g_totBytes / mb, g_totTicks * 1000.0 / g_freq, g_totTicksRender * 1000.0 / g_freq);
    }
    ReportHandleTypes();
    ReportThreads(seconds);
}

// O relatorio aloca memoria (textos, listas). Com o espaco de enderecos no fim, a alocacao falha e a excecao C++
// derrubaria o jogo a partir do nosso diagnostico (visto no teste longo de 12/12/2026). Diagnostico nunca derruba.
void SafeReport() {
    try {
        Report();
    } catch (...) {
        LOG_W("[MemDiag] Relatorio pulado: sem memoria para montar o texto");
    }
}

// Relatorio periodico em prioridade baixa, para a medicao nao causar a travada que procura.
DWORD WINAPI ReportThread(LPVOID) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    SafeReport();  // base da CPU por thread
    for (;;) {
        Sleep(static_cast<DWORD>(g_reportSec) * 1000);
        SafeReport();
    }
}

}  // namespace

void Configure(bool enabled, int reportSeconds, int spikeMs) {
    g_enabled = enabled;
    g_reportSec = reportSeconds > 0 ? reportSeconds : 30;
    g_spikeMs = spikeMs > 0 ? spikeMs : 50;
}

bool Enabled() { return g_enabled; }

void InstallHooks() {
    if (!g_enabled) return;
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    g_freq = f.QuadPart;
    g_open = new std::map<HANDLE, std::string>();  // nunca liberado: hooks podem rodar ate o fim do processo
    HMODULE mods[] = {GetModuleHandleW(nullptr), GetModuleHandleW(L"DFEngine.dll")};
    for (HMODULE m : mods) {
        if (!m) continue;
        void* orig = nullptr;
        bool r = HookIat(m, "KERNEL32.dll", "ReadFile", reinterpret_cast<void*>(&H_ReadFile), &orig);
        if (r && !o_ReadFile) o_ReadFile = reinterpret_cast<ReadFileFn>(orig);
        orig = nullptr;
        bool c = HookIat(m, "KERNEL32.dll", "CreateFileA", reinterpret_cast<void*>(&H_CreateFileA), &orig);
        if (c && !o_CreateFileA) o_CreateFileA = reinterpret_cast<CreateFileAFn>(orig);
        orig = nullptr;
        bool h = HookIat(m, "KERNEL32.dll", "CloseHandle", reinterpret_cast<void*>(&H_CloseHandle), &orig);
        if (h && !o_CloseHandle) o_CloseHandle = reinterpret_cast<CloseHandleFn>(orig);
        orig = nullptr;
        bool ea = HookIat(m, "KERNEL32.dll", "CreateEventA", reinterpret_cast<void*>(&H_CreateEventA), &orig);
        if (ea && !o_CreateEventA) o_CreateEventA = reinterpret_cast<CreateEventAFn>(orig);
        orig = nullptr;
        bool ew = HookIat(m, "KERNEL32.dll", "CreateEventW", reinterpret_cast<void*>(&H_CreateEventW), &orig);
        if (ew && !o_CreateEventW) o_CreateEventW = reinterpret_cast<CreateEventWFn>(orig);
        LOG_I("[MemDiag] Hooks de eventos em %s: CreateEventA %s, CreateEventW %s, CloseHandle %s",
              m == mods[0] ? "SR2_pc.exe" : "DFEngine.dll", ea ? "ok" : "-", ew ? "ok" : "-", h ? "ok" : "-");
        LOG_I("[MemDiag] Hooks em %s: ReadFile %s, CreateFileA %s", m == mods[0] ? "SR2_pc.exe" : "DFEngine.dll",
              r ? "ok" : "nao importado", c ? "ok" : "nao importado");
    }
}

void Start() {
    if (!g_enabled) return;
    LOG_I("[MemDiag] Diagnostico ativo: relatorio a cada %d s, travada = quadro >= %d ms e >= 3x a mediana", g_reportSec,
          g_spikeMs);
    HANDLE t = CreateThread(nullptr, 0, ReportThread, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
}

void OnPresent() {
    if (!g_enabled) return;
    g_renderTid = GetCurrentThreadId();
    int64_t now = Qpc();
    // pega e zera os contadores do quadro que acabou
    LONG reads = InterlockedExchange(&g_frReads, 0), opens = InterlockedExchange(&g_frOpens, 0),
         async = InterlockedExchange(&g_frAsync, 0);
    LONG64 bytes = InterlockedExchange64(&g_frBytes, 0), ticks = InterlockedExchange64(&g_frTicks, 0),
           ticksRender = InterlockedExchange64(&g_frTicksRender, 0);
    if (g_lastPresent) {
        double ms = static_cast<double>(now - g_lastPresent) * 1000.0 / g_freq;
        double median = 0;
        if (g_spikes.Feed(ms, g_spikeMs, 3.0, &median)) {
            ++g_spikeCount;
            g_worstMs = std::max(g_worstMs, ms);
            if (g_spikeCount <= kMaxSpikeLogs)
                LOG_I("[MemDiag] TRAVADA: quadro de %.0f ms (mediana %.1f ms); no quadro: %ld leituras (%ld assincronas), "
                      "%.0f KB, %.1f ms em ReadFile, %.1f ms disso na thread de render; %ld arquivos abertos",
                      ms, median, reads, async, bytes / 1024.0, ticks * 1000.0 / g_freq, ticksRender * 1000.0 / g_freq,
                      opens);
            else if (g_spikeCount == kMaxSpikeLogs + 1)
                LOG_I("[MemDiag] Limite de %ld travadas registradas; as proximas so entram no resumo final", kMaxSpikeLogs);
        }
    }
    g_lastPresent = now;
}

void LogTotals() {
    if (!g_enabled) return;
    const double mb = 1024.0 * 1024.0;
    LOG_I("[MemDiag] Resumo da sessao: %ld travadas (pior %.0f ms); pico de memoria privada %.0f MB; pico do espaco usado "
          "%.0f MB; menor 'maior bloco livre' %.0f MB; %lld leituras, %.1f MB lidos",
          g_spikeCount, g_worstMs, g_maxPrivate / mb, g_maxUsed / mb,
          g_minLargestFree == ~0ull ? 0.0 : g_minLargestFree / mb, g_totReads, g_totBytes / mb);
}

}  // namespace mem_diag
}  // namespace sr2fix
