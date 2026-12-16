#include "fixes/pool_diag.h"

#include <windows.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core/log.h"
#include "core/patch.h"
#include "fixes/debug_vars.h"
#include "fixes/pool_rules.h"

namespace sr2fix {
namespace pool_diag {
namespace {

bool g_enabled = false;
int g_reportSec = 60;

const char* const kClasses[] = {".?AVmempool@@",         ".?AVstatic_mempool_base@@", ".?AVvirtual_mempool@@",
                                ".?AVcompacting_mempool@@", ".?AVpage_mempool@@",       ".?AVtracked_mempool@@",
                                ".?AVsplit_page_mempool@@", ".?AVasync_mempool@@",      ".?AVasync_virtual_mempool@@"};

struct Pool {
    uint8_t* obj;
    std::string name;
    pool_rules::Usage u;
    bool warned;
};
std::vector<Pool> g_pools;
std::vector<uint32_t> g_vtables;
CRITICAL_SECTION g_lock;
volatile LONG g_started = 0;

typedef uint32_t(__thiscall* GetterFn)(void*);

struct Image {
    uintptr_t start, end;
};

Image ExeImage() {
    HMODULE exe = GetModuleHandleW(nullptr);
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exe);
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const uint8_t*>(exe) + dos->e_lfanew);
    uintptr_t s = reinterpret_cast<uintptr_t>(exe);
    return {s, s + nt->OptionalHeader.SizeOfImage};
}

bool Readable(DWORD prot) {
    if (prot & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    return (prot & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                    PAGE_EXECUTE_WRITECOPY)) != 0;
}
bool Writable(DWORD prot) {
    if (prot & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    return (prot & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

// Chama fn(region, size) para cada regiao da imagem do exe que passa no filtro.
template <typename Filter, typename Fn>
void ForRegions(const Image& im, Filter ok, Fn fn) {
    MEMORY_BASIC_INFORMATION mbi;
    for (uintptr_t p = im.start; p < im.end && VirtualQuery(reinterpret_cast<void*>(p), &mbi, sizeof(mbi));
         p = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize) {
        if (mbi.State != MEM_COMMIT || !ok(mbi.Protect)) continue;
        uint8_t* b = static_cast<uint8_t*>(mbi.BaseAddress);
        size_t size = mbi.RegionSize;
        if (reinterpret_cast<uintptr_t>(b) + size > im.end) size = im.end - reinterpret_cast<uintptr_t>(b);
        fn(b, size);
    }
}

// Valores de 32 bits alinhados iguais a v na imagem (todas as posicoes).
std::vector<uintptr_t> FindDword(const Image& im, uint32_t v) {
    std::vector<uintptr_t> out;
    ForRegions(im, Readable, [&](uint8_t* b, size_t size) {
        for (size_t o = 0; o + 4 <= size; o += 4)
            if (*reinterpret_cast<const uint32_t*>(b + o) == v) out.push_back(reinterpret_cast<uintptr_t>(b + o));
    });
    return out;
}

// Acha a vtable de uma classe pelo RTTI do MSVC: nome -> descritor de tipo (8 bytes antes) -> locator -> ponteiro logo antes
// da vtable. Cada passo exige exatamente 1 resultado; senao devolve 0.
uint32_t VtableFor(const Image& im, const char* cls) {
    size_t n = std::strlen(cls) + 1;
    uintptr_t name = 0;
    int hits = 0;
    ForRegions(im, Readable, [&](uint8_t* b, size_t size) {
        for (size_t o = 0; o + n <= size; o += 4)
            if (std::memcmp(b + o, cls, n) == 0) {
                name = reinterpret_cast<uintptr_t>(b + o);
                ++hits;
            }
    });
    if (hits != 1) return 0;
    uint32_t td = static_cast<uint32_t>(name - 8);
    uint32_t col = 0;
    int cols = 0;
    ForRegions(im, Readable, [&](uint8_t* b, size_t size) {
        size_t o = 0;
        while (o < size) {
            size_t f = pool_rules::FindCol(b + o, size - o, td);
            if (f == SIZE_MAX) break;
            col = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(b + o + f));
            ++cols;
            o += f + 4;
        }
    });
    if (cols != 1) return 0;
    std::vector<uintptr_t> refs = FindDword(im, col);
    if (refs.size() != 1) return 0;
    return static_cast<uint32_t>(refs[0] + 4);
}

// Uso do pool pelos getters da propria classe. So chama se o codigo for um getter simples; __except cobre pool ja liberado.
bool ReadUsage(uint8_t* obj, uint32_t* used, uint32_t* total) {
    __try {
        auto vt = *reinterpret_cast<uint8_t***>(obj);
        uint8_t* fFree = vt[pool_rules::kFreeSlot];
        uint8_t* fTotal = vt[pool_rules::kTotalSlot];
        if (!pool_rules::IsSimpleGetter(fFree) || !pool_rules::IsSimpleGetter(fTotal)) return false;
        uint32_t fr = reinterpret_cast<GetterFn>(fFree)(obj);
        uint32_t t = reinterpret_cast<GetterFn>(fTotal)(obj);
        if (fr > t) return false;
        *used = t - fr;
        *total = t;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Lista os objetos de pool (vtable conhecida + nome valido) na parte gravavel da imagem.
void Scan(const Image& im) {
    std::vector<Pool> found;
    ForRegions(im, Writable, [&](uint8_t* b, size_t size) {
        for (size_t o = 0; o + pool_rules::kNameOffset + pool_rules::kNameLen <= size; o += 4) {
            uint32_t v = *reinterpret_cast<const uint32_t*>(b + o);
            if (std::find(g_vtables.begin(), g_vtables.end(), v) == g_vtables.end()) continue;
            const char* name = reinterpret_cast<const char*>(b + o + pool_rules::kNameOffset);
            if (!pool_rules::ValidName(name)) continue;
            uint32_t used = 0, total = 0;
            if (!ReadUsage(b + o, &used, &total) || !total) continue;
            found.push_back({b + o, name, {}, false});
        }
    });
    EnterCriticalSection(&g_lock);
    for (const Pool& f : found) {
        bool known = false;
        for (const Pool& p : g_pools) known |= p.obj == f.obj;
        if (!known) g_pools.push_back(f);
    }
    LeaveCriticalSection(&g_lock);
}

void Sample() {
    EnterCriticalSection(&g_lock);
    for (Pool& p : g_pools) {
        uint32_t used = 0, total = 0;
        if (!ReadUsage(p.obj, &used, &total)) continue;
        p.u.used = used;
        p.u.total = total;
        if (used > p.u.peak) p.u.peak = used;
        if (!p.warned && pool_rules::Percent(used, total) >= 98) {
            p.warned = true;
            LOG_I("[Pools] %s cheio: %.2f de %.2f MB (%d%%)", p.name.c_str(), used / 1048576.0, total / 1048576.0,
                  pool_rules::Percent(used, total));
        }
    }
    LeaveCriticalSection(&g_lock);
}

void Report(const char* title, size_t maxLines) {
    EnterCriticalSection(&g_lock);
    std::vector<const Pool*> v;
    for (const Pool& p : g_pools)
        if (p.u.peak) v.push_back(&p);
    std::sort(v.begin(), v.end(), [](const Pool* a, const Pool* b) {
        int pa = pool_rules::Percent(a->u.peak, a->u.total), pb = pool_rules::Percent(b->u.peak, b->u.total);
        return pa != pb ? pa > pb : a->u.total > b->u.total;
    });
    LOG_I("[Pools] %s: %zu pools; os mais cheios (pico):", title, g_pools.size());
    for (size_t i = 0; i < v.size() && i < maxLines; ++i)
        LOG_I("[Pools]   %-36s pico %7.2f / %7.2f MB (%3d%%), agora %3d%%", v[i]->name.c_str(),
              v[i]->u.peak / 1048576.0, v[i]->u.total / 1048576.0, pool_rules::Percent(v[i]->u.peak, v[i]->u.total),
              pool_rules::Percent(v[i]->u.used, v[i]->u.total));
    LeaveCriticalSection(&g_lock);
}

// ---- Avisos do proprio jogo ("Mempool %s is out of memory...", "Mempool \"%s\" not large enough!") ----
// O jogo formata esses avisos e descarta (sem console). Um desvio no inicio das duas funcoes que recebem o texto
// copia a mensagem para o nosso log e segue para a funcao original, sem mudar nada no comportamento.

struct Warn {
    const char* fmt;
    LONG count;
};
Warn g_warns[48];
int g_warnKinds = 0;
SRWLOCK g_warnLock = SRWLOCK_INIT;
void* g_origPrint = nullptr;
void* g_origError = nullptr;

// Conta por formato (o ponteiro do texto no exe identifica o aviso). Devolve quantas vezes ele ja apareceu.
LONG CountWarn(const char* fmt) {
    AcquireSRWLockExclusive(&g_warnLock);
    LONG n = 0;
    for (int i = 0; i < g_warnKinds; ++i)
        if (g_warns[i].fmt == fmt) n = ++g_warns[i].count;
    if (!n && g_warnKinds < static_cast<int>(sizeof(g_warns) / sizeof(g_warns[0]))) {
        g_warns[g_warnKinds++] = {fmt, 1};
        n = 1;
    }
    ReleaseSRWLockExclusive(&g_warnLock);
    return n;
}

void FormatWarn(char* buf, size_t size, const char* fmt, va_list args) {
    __try {
        _vsnprintf_s(buf, size, _TRUNCATE, fmt, args);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        strcpy_s(buf, size, "(mensagem ilegivel)");
    }
}

// kind 0 = printf do jogo (so as mensagens de pool), 1 = funcao de erro (todas).
void __cdecl OnGameMessage(const char* fmt, va_list args, int kind) {
    if (!fmt || IsBadStringPtrA(fmt, 512)) return;
    if (kind == 0 && !pool_rules::IsPoolMessage(fmt)) return;
    LONG n = CountWarn(fmt);
    if (n > 20 && n % 100 != 0) return;  // nao inundar o log
    char buf[512];
    FormatWarn(buf, sizeof(buf), fmt, args);
    size_t len = std::strlen(buf);
    while (len && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) buf[--len] = 0;
    LOG_W("[Pools] Aviso do jogo (vez %ld%s): %s", n, n == 20 ? "; proximas so a cada 100" : "", buf);
}

// Entrada: [esp] retorno, [esp+4] texto, [esp+8] argumentos. Funcoes cdecl, entao eax pode ser usado.
__declspec(naked) void H_Print() {
    __asm {
        lea eax, [esp + 8]
        push 0
        push eax
        push dword ptr [esp + 12]
        call OnGameMessage
        add esp, 12
        jmp dword ptr [g_origPrint]
    }
}
__declspec(naked) void H_Error() {
    __asm {
        lea eax, [esp + 8]
        push 1
        push eax
        push dword ptr [esp + 12]
        call OnGameMessage
        add esp, 12
        jmp dword ptr [g_origError]
    }
}

// Acha a funcao que recebe o texto: texto pelo conteudo, depois "push texto / call funcao" no codigo.
uintptr_t FindSink(const Image& im, const char* text) {
    uint32_t str = 0;
    int strHits = 0;
    ForRegions(im, Readable, [&](uint8_t* b, size_t size) {
        uint32_t a = debug_vars::FindString(b, size, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(b)), text);
        if (a) {
            str = a;
            ++strHits;
        }
    });
    if (strHits != 1) return 0;
    uint32_t target = 0;
    int calls = 0;
    bool mixed = false;
    ForRegions(im, [](DWORD prot) { return (prot & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE)) != 0; },
               [&](uint8_t* b, size_t size) {
                   uint32_t t = 0;
                   int n = pool_rules::CallAfterPush(b, size, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(b)),
                                                     str, &t);
                   if (!n) return;
                   if (calls && t != target) mixed = true;
                   target = t;
                   calls += n;
               });
    if (!calls || mixed || target < im.start || target + 16 > im.end) return 0;
    return target;
}

void InstallWarnHooks(const Image& im) {
    struct Sink {
        const char* text;
        void* hook;
        void** orig;
        const char* what;
    } sinks[] = {
        {"Mempool %s is out of memory allocating %d bytes, %d bytes left of %d total! (or it had a bad alloc call)\n",
         reinterpret_cast<void*>(&H_Print), &g_origPrint, "printf do jogo"},
        {"Mempool \"%s\" not large enough!", reinterpret_cast<void*>(&H_Error), &g_origError, "funcao de erro"},
    };
    for (const Sink& s : sinks) {
        uintptr_t fn = FindSink(im, s.text);
        size_t len = fn ? pool_rules::PrologueLen(reinterpret_cast<const uint8_t*>(fn)) : 0;
        if (!fn || !len) {
            LOG_W("[Pools] %s nao encontrada (ou com inicio diferente); esses avisos nao serao registrados", s.what);
            continue;
        }
        if (!patch::Detour("Pools", s.what, fn, len, s.hook, s.orig)) {
            LOG_W("[Pools] Nao foi possivel desviar %s em 0x%08X", s.what, static_cast<uint32_t>(fn));
            continue;
        }
        LOG_I("[Pools] Avisos de memoria do jogo: %s em 0x%08X registrada no log", s.what, static_cast<uint32_t>(fn));
    }
}

void LogWarnTotals() {
    if (!TryAcquireSRWLockShared(&g_warnLock)) return;  // no detach a dona do lock pode ter morrido
    if (!g_warnKinds) LOG_I("[Pools] Nenhum aviso de memoria do jogo nesta sessao");
    for (int i = 0; i < g_warnKinds; ++i) {
        char head[96];
        strncpy_s(head, g_warns[i].fmt, _TRUNCATE);
        for (char* c = head; *c; ++c)
            if (*c == '\n' || *c == '\r') *c = ' ';
        LOG_I("[Pools]   aviso \"%s\": %ld vezes", head, g_warns[i].count);
    }
    ReleaseSRWLockShared(&g_warnLock);
}

DWORD WINAPI Thread(void*) {
    Image im = ExeImage();
    InstallWarnHooks(im);
    for (const char* c : kClasses) {
        uint32_t vt = VtableFor(im, c);
        if (vt) g_vtables.push_back(vt);
        else LOG_W("[Pools] Classe %s nao encontrada pela RTTI", c);
    }
    if (g_vtables.empty()) {
        LOG_W("[Pools] Nenhuma classe de pool encontrada; medicao desligada");
        return 0;
    }
    Scan(im);
    LOG_I("[Pools] %zu classes de pool, %zu pools na imagem do exe", g_vtables.size(), g_pools.size());
    InterlockedExchange(&g_started, 1);
    DWORD lastScan = GetTickCount(), lastReport = GetTickCount();
    for (;;) {
        Sleep(500);
        Sample();
        DWORD now = GetTickCount();
        if (now - lastScan > 30000) {  // pools criados depois (cutscenes, interiores)
            lastScan = now;
            Scan(im);
        }
        if (now - lastReport > static_cast<DWORD>(g_reportSec) * 1000) {
            lastReport = now;
            Report("Relatorio", 15);
        }
    }
}

}  // namespace

void Configure(bool enabled, int reportSeconds) {
    g_enabled = enabled;
    g_reportSec = reportSeconds;
}

void Start() {
    if (!g_enabled) return;
    InitializeCriticalSection(&g_lock);
    HANDLE t = CreateThread(nullptr, 0, Thread, nullptr, 0, nullptr);
    if (t) {
        SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL);
        CloseHandle(t);
    }
}

void LogTotals() {
    if (!g_enabled || !g_started) return;
    // O jogo esta fechando: se a thread do relatorio estiver com o lock, desiste em vez de segurar o encerramento.
    if (!TryEnterCriticalSection(&g_lock)) return;
    LeaveCriticalSection(&g_lock);
    Report("Resumo da sessao", 40);
    LogWarnTotals();
}

}  // namespace pool_diag
}  // namespace sr2fix
