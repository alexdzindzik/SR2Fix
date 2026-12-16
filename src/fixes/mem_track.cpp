#include "fixes/mem_track.h"

#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

#include "core/log.h"
#include "core/patch.h"
#include "fixes/diag_math.h"
#include "fixes/mem_track_rules.h"
#include "fixes/pool_rules.h"

// ============================================================================================================
// Pontos de desvio (exe da GOG, SHA-256 91890deda8c6169b20697fc1a174a1f30347e5e96ed91baaf4e221c8cac1a8e8).
// Os enderecos abaixo sao so documentacao: o codigo acha cada funcao pela assinatura (AOB) e so desvia se ela
// aparecer exatamente uma vez no codigo do exe. Convencoes conferidas no assembly (Ghidra 12.2 via REA, 13/12/2026);
// detalhes em research/rea-piloto-alocadores.md.
//
// H1 virtual_mempool::alloc                 0xBFCA60  __thiscall(this=ecx, size, align)  ret 8   -> eax ponteiro/0
//    inicio original: 6A FF / 68 D8 32 DA 00 (push -1; push imm32 do handler SEH). 7 bytes copiados para o
//    trampolim: instrucoes inteiras, sem endereco relativo (o imm32 e absoluto e o exe nao tem ASLR).
// H2 virtual_mempool::init                  0xBFC630  __thiscall(this, pagepool, name, size, flags, align)  ret 0x14
//    inicio original: 6A FF / 68 98 33 DA 00. Reserva com VirtualAlloc(MEM_RESERVE) e grava base em +0x38 e
//    capacidade em +0x3C (via init da base 0xC00CA0). Retorno sem uso (void).
// H3 virtual_mempool::rollback (decommit)   0xBFC870  __thiscall(this, mark; -1 = +0x48)  ret 4  -> al 1/0
//    inicio original: 6A FF / 68 38 33 DA 00. Grava uso (+0x44) = mark e devolve as paginas acima.
// H4 static_mempool_base::alloc             0xC00DB0  __thiscall(this, size, align)  ret 8   -> eax ponteiro/0
//    inicio original: 55 / 8B EC / 83 E4 C0 (push ebp; mov ebp,esp; and esp,-64): 6 bytes, sem endereco relativo.
//
// Fora desta fase (ver relatorio): H5 0xC153A0 (contador do page pool; convencao fora do padrao, ESI = pool, e e
// chamado tanto no commit quanto no decommit), H6 _malloc 0xC96CFF e H7 _free 0xC96BAD (sem hook de malloc agora).
//
// Campos lidos dos objetos de pool (conferidos no assembly de H1/H2/H3):
//   +0x00 vtable  +0x0C nome char[0x20]  +0x38 base  +0x3C capacidade (reservado)  +0x44 em uso  +0x68 commit
// ============================================================================================================

namespace sr2fix {
namespace mem_track {
namespace {

using mem_track_rules::PoolStat;

bool g_enabled = false;
int g_intervalSec = 60;
std::wstring g_dir;
DWORD g_t0 = 0;
volatile LONG g_loadEndMs = 0;   // 0 = fase 2 ainda nao comecou
volatile LONG g_started = 0;
volatile LONG g_tableFull = 0;   // allocs de pools que nao couberam na tabela
volatile LONG g_lateCount = 0;
volatile LONG g_inReport = 0;  // relatorio em andamento (no detach a thread pode ter morrido no meio)
int g_hooks = 0;

const DWORD kLoadGraceMs = 180000;  // carga inicial: ate 3 min depois da fase 2 (menu + carregar o save)
const uint32_t kSlots = 4096;
PoolStat g_table[kSlots];

const size_t kOffName = 0x0C, kOffBase = 0x38, kOffCap = 0x3C, kOffUsed = 0x44, kOffCommit = 0x68;

DWORD NowMs() { return GetTickCount() - g_t0; }

uint32_t ReadU32(const void* obj, size_t off) {
    __try {
        return *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(obj) + off);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

bool NameOk(const void* obj) {
    __try {
        return pool_rules::ValidName(static_cast<const char*>(obj) + kOffName);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

typedef uint32_t(__thiscall* GetterFn)(const void*);
// Pools estaticos: capacidade e uso pelos getters da vtable ([3] livre, [5] total), como o pool_diag; o campo +0x44
// nao e o uso em todas as 5 classes que dividem o alloc estatico. Getter so e chamado se for curto e sem efeitos.
bool StaticUsage(const void* obj, uint32_t* used, uint32_t* total) {
    __try {
        auto vt = *reinterpret_cast<uint8_t* const* const*>(obj);
        uint8_t* fFree = vt[pool_rules::kFreeSlot];
        uint8_t* fTotal = vt[pool_rules::kTotalSlot];
        if (!pool_rules::IsSimpleGetter(fFree) || !pool_rules::IsSimpleGetter(fTotal)) return false;
        uint32_t fr = reinterpret_cast<GetterFn>(fFree)(obj), t = reinterpret_cast<GetterFn>(fTotal)(obj);
        if (fr > t) return false;
        *used = t - fr;
        *total = t;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Copia o nome do pool (ASCII imprimivel) para out; false se ilegivel.
bool ReadName(const void* obj, char* out, size_t cap) {
    __try {
        const char* p = static_cast<const char*>(obj) + kOffName;
        size_t i = 0;
        for (; i + 1 < cap && i < 0x20 && p[i]; ++i) {
            unsigned char c = static_cast<unsigned char>(p[i]);
            out[i] = (c >= 32 && c <= 126) ? p[i] : '?';
        }
        out[i] = 0;
        return i > 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        strcpy_s(out, cap, "(ilegivel)");
        return false;
    }
}

PoolStat* Stat(void* self, mem_track_rules::Kind kind) {
    PoolStat* s = mem_track_rules::FindOrAdd(g_table, kSlots, self, true);
    if (!s) {
        InterlockedIncrement(&g_tableFull);
        return nullptr;
    }
    if (s->kind == mem_track_rules::kUnknown) {
        InterlockedCompareExchange(&s->vtable, static_cast<LONG>(ReadU32(self, 0)), 0);
        InterlockedCompareExchange(&s->kind, kind, mem_track_rules::kUnknown);
        InterlockedCompareExchange(&s->createdMs, -1, 0);  // visto pela primeira vez sem init: existia antes
    }
    return s;
}

// ---- Hooks (threads do jogo: so Interlocked, sem lock) ----

typedef void*(__thiscall* AllocFn)(void*, uint32_t, uint32_t);
typedef uint32_t(__thiscall* InitFn)(void*, void*, const char*, uint32_t, uint32_t, uint32_t);
typedef uint32_t(__thiscall* RollbackFn)(void*, int);
AllocFn g_origVAlloc = nullptr;
InitFn g_origVInit = nullptr;
RollbackFn g_origRollback = nullptr;
AllocFn g_origSAlloc = nullptr;

void CountAlloc(void* self, mem_track_rules::Kind kind, void* r, uint32_t size) {
    PoolStat* s = Stat(self, kind);
    if (!s) return;
    if (r) {
        InterlockedIncrement(&s->allocs);
        InterlockedIncrement(&s->liveAllocs);
        InterlockedExchangeAdd64(&s->bytes, size);
    } else {
        InterlockedIncrement(&s->fails);
    }
}

// __fastcall com o 2o parametro (edx) ignorado = mesma pilha de um __thiscall.
void* __fastcall H_VAlloc(void* self, void*, uint32_t size, uint32_t align) {
    void* r = g_origVAlloc(self, size, align);
    CountAlloc(self, mem_track_rules::kVirtual, r, size);
    return r;
}

void* __fastcall H_SAlloc(void* self, void*, uint32_t size, uint32_t align) {
    void* r = g_origSAlloc(self, size, align);
    CountAlloc(self, mem_track_rules::kStatic, r, size);
    return r;
}

// O rollback devolve o pool ate uma marca. Nao da para saber quantas alocacoes sairam; so o pool vazio zera a conta.
uint32_t __fastcall H_Rollback(void* self, void*, int mark) {
    uint32_t r = g_origRollback(self, mark);
    if (r & 0xFF) {
        PoolStat* s = mem_track_rules::FindOrAdd(g_table, kSlots, self, false);
        if (s && ReadU32(self, kOffUsed) == 0) InterlockedExchange(&s->liveAllocs, 0);
    }
    return r;
}

void OnInit(void* self, uint32_t askedSize) {
    bool added = false;
    PoolStat* s = mem_track_rules::FindOrAdd(g_table, kSlots, self, true, &added);
    if (!s) {
        InterlockedIncrement(&g_tableFull);
        return;
    }
    InterlockedExchange(&s->kind, mem_track_rules::kVirtual);
    InterlockedExchange(&s->vtable, static_cast<LONG>(ReadU32(self, 0)));
    LONG n = InterlockedIncrement(&s->inits);
    if (n > 1) {  // mesmo objeto reiniciado: comeca a contar de novo
        InterlockedExchange(&s->allocs, 0);
        InterlockedExchange(&s->liveAllocs, 0);
        InterlockedExchange(&s->fails, 0);
        InterlockedExchange64(&s->bytes, 0);
    }
    DWORD now = NowMs();
    InterlockedExchange(&s->createdMs, static_cast<LONG>(now));
    bool late = mem_track_rules::IsLate(now, static_cast<uint32_t>(g_loadEndMs));
    InterlockedExchange(&s->late, late ? 1 : 0);
    uint32_t base = ReadU32(self, kOffBase), cap = ReadU32(self, kOffCap);
    if (late) {
        InterlockedIncrement(&g_lateCount);
        char name[40];
        ReadName(self, name, sizeof(name));
        LOG_W("[MemTrack] Pool criado depois da carga inicial: \"%s\" (objeto 0x%08X), reserva %.2f MB em 0x%08X%s, "
              "%u s de jogo",
              name, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(self)), cap / 1048576.0, base,
              base ? "" : " (RESERVA FALHOU)", now / 1000);
    } else if (!base) {
        char name[40];
        ReadName(self, name, sizeof(name));
        LOG_W("[MemTrack] Pool \"%s\": reserva de %.2f MB falhou", name, askedSize / 1048576.0);
    }
}

uint32_t __fastcall H_VInit(void* self, void*, void* pagePool, const char* name, uint32_t size, uint32_t flags,
                            uint32_t align) {
    uint32_t r = g_origVInit(self, pagePool, name, size, flags, align);
    OnInit(self, size);
    return r;
}

struct Site {
    const char* name;
    const char* aob;
    size_t len;          // bytes copiados para o trampolim
    const uint8_t* lead; // bytes fixos do inicio (conferidos de novo antes do desvio)
    size_t leadLen;
    void* hook;
    void** orig;
};

const uint8_t kSehLead[] = {0x6A, 0xFF, 0x68};                   // push -1; push imm32
const uint8_t kStaticLead[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xC0};  // push ebp; mov ebp,esp; and esp,-64

// ---- Relatorio (thread propria, sem hooks) ----

FILE* g_csv = nullptr;

struct Row {
    PoolStat* s;
    char name[40];
    uint32_t addr, reserved, committed, used;
};

struct Prev {
    uint32_t addr, reserved, committed, used;
};
std::vector<Prev> g_prev;

FILE* OpenCsv() {
    std::wstring path = g_dir + L"\\sr2fix_memtrack.csv";
    std::wstring prev = g_dir + L"\\sr2fix_memtrack.prev.csv";
    MoveFileExW(path.c_str(), prev.c_str(), MOVEFILE_REPLACE_EXISTING);
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f) return nullptr;
    std::fputs(mem_track_rules::CsvHeader(), f);
    std::fflush(f);
    return f;
}

int g_skipped = 0;  // linhas descartadas no ultimo relatorio (so a thread do relatorio usa)

std::vector<Row> Collect() {
    g_skipped = 0;
    std::vector<Row> rows;
    for (uint32_t i = 0; i < kSlots; ++i) {
        PoolStat* s = &g_table[i];
        void* obj = s->key;
        if (!obj) continue;
        Row r{};
        r.s = s;
        r.addr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(obj));
        ReadName(obj, r.name, sizeof(r.name));
        if (s->kind == mem_track_rules::kVirtual) {
            r.reserved = ReadU32(obj, kOffCap);
            r.used = ReadU32(obj, kOffUsed);
            r.committed = ReadU32(obj, kOffCommit);
        } else if (!StaticUsage(obj, &r.used, &r.reserved)) {
            ++g_skipped;
            continue;
        } else {
            r.committed = r.reserved;
        }
        if (!mem_track_rules::PlausibleRow(ReadU32(obj, 0), static_cast<uint32_t>(s->vtable), NameOk(obj), r.reserved,
                                           r.committed, r.used)) {
            ++g_skipped;  // objeto destruido ou reaproveitado: fora do relatorio deste intervalo
            continue;
        }
        rows.push_back(r);
    }
    return rows;
}

void Report(bool final) {
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc));
    diag::VaSummary va;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    for (char* p = static_cast<char*>(si.lpMinimumApplicationAddress); p < si.lpMaximumApplicationAddress;) {
        MEMORY_BASIC_INFORMATION m{};
        if (!VirtualQuery(p, &m, sizeof(m))) break;
        va.Add(m.State, m.RegionSize);
        p = static_cast<char*>(m.BaseAddress) + m.RegionSize;
    }
    std::vector<Row> rows = Collect();
    uint32_t t = NowMs() / 1000;
    const double mb = 1048576.0;
    uint64_t vRes = 0, vCom = 0, vUsed = 0, sRes = 0, sUsed = 0;
    int nVirt = 0, nStat = 0;
    for (const Row& r : rows) {
        if (r.s->kind == mem_track_rules::kVirtual) {
            ++nVirt;
            vRes += r.reserved;
            vCom += r.committed;
            vUsed += r.used;
        } else {
            ++nStat;
            sRes += r.reserved;
            sUsed += r.used;
        }
    }
    LOG_I("[MemTrack] %s t=%us: privada %.0f MB; 32 bits: commit %.0f, reservado %.0f, livre %.0f MB, maior bloco "
          "livre %.0f MB; pools virtuais %d (reserva %.1f, commit %.1f, uso %.1f MB), estaticos %d (cap %.1f, uso "
          "%.1f MB); criados depois da carga: %ld; registros fora do relatorio (destruidos/reusados): %d",
          final ? "Resumo" : "Intervalo", t, pmc.PrivateUsage / mb, va.committed / mb, va.reserved / mb, va.free / mb,
          va.largestFree / mb, nVirt, vRes / mb, vCom / mb, vUsed / mb, nStat, sRes / mb, sUsed / mb, g_lateCount, g_skipped);
    // Pools que mais cresceram (reserva + commit) desde o intervalo anterior.
    struct Growth {
        int64_t d;
        const Row* r;
    };
    std::vector<Growth> grow;
    for (const Row& r : rows) {
        int64_t before = 0;
        for (const Prev& p : g_prev)
            if (p.addr == r.addr) before = static_cast<int64_t>(p.reserved) + p.committed;
        int64_t d = static_cast<int64_t>(r.reserved) + r.committed - before;
        if (d >= 1048576) grow.push_back({d, &r});
    }
    std::sort(grow.begin(), grow.end(), [](const Growth& a, const Growth& b) { return a.d > b.d; });
    for (size_t i = 0; i < grow.size() && i < 5 && !g_prev.empty(); ++i)
        LOG_I("[MemTrack]   cresceu: \"%s\" +%.1f MB (reserva %.1f, commit %.1f, uso %.1f MB, %ld allocs vivos)",
              grow[i].r->name, grow[i].d / mb, grow[i].r->reserved / mb, grow[i].r->committed / mb,
              grow[i].r->used / mb, grow[i].r->s->liveAllocs);
    if (g_tableFull) LOG_W("[MemTrack] Tabela de pools cheia: %ld allocs sem pool registrado", g_tableFull);
    g_prev.clear();
    for (const Row& r : rows) g_prev.push_back({r.addr, r.reserved, r.committed, r.used});
    if (final || !g_csv) return;  // no detach o arquivo pode estar com a thread que morreu
    char line[512];
    mem_track_rules::CsvProcRow(line, sizeof(line), t, va.committed, va.reserved, va.free, va.largestFree,
                                pmc.PrivateUsage);
    std::fputs(line, g_csv);
    for (const Row& r : rows) {
        mem_track_rules::CsvPoolRow(line, sizeof(line), t, r.name, r.addr, r.s->kind, r.reserved, r.committed, r.used,
                                    r.s->liveAllocs, r.s->allocs, r.s->bytes, r.s->fails, r.s->late);
        std::fputs(line, g_csv);
    }
    std::fflush(g_csv);
}

DWORD WINAPI Thread(void*) {
    g_csv = OpenCsv();
    if (!g_csv) LOG_W("[MemTrack] Nao foi possivel criar sr2fix_memtrack.csv; so o log sera gravado");
    InterlockedExchange(&g_started, 1);
    for (;;) {
        InterlockedExchange(&g_inReport, 1);
        Report(false);
        InterlockedExchange(&g_inReport, 0);
        Sleep(static_cast<DWORD>(g_intervalSec) * 1000);
    }
}

}  // namespace

void Configure(bool enabled, int intervalSeconds, const std::wstring& dir) {
    g_enabled = enabled;
    g_intervalSec = intervalSeconds;
    g_dir = dir;
    g_t0 = GetTickCount();
}

bool Enabled() { return g_enabled; }
int HooksInstalled() { return g_hooks; }

// Fase 1 (laterPhase = false): no exe da GOG o codigo ja esta legivel. No exe da Steam o SteamStub so decifra o
// codigo depois do DllMain: nenhuma assinatura aparece e a fase 2 tenta de novo os pontos que faltaram.
bool g_siteDone[4] = {};

void TryInstall(bool laterPhase) {
    static const Site sites[] = {
        {"virtual_mempool::alloc",
         "6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 51 53 55 56 57 A1 ?? ?? ?? ?? 33 C4 50 8D 44 24 18 64 A3 00 00 "
         "00 00 8B F1 8A 46 04 3C 01 74 0B 8B 16 8B 42 04 FF D0 84 C0 75 14 68 ?? ?? ?? ?? E8",
         7, kSehLead, sizeof(kSehLead), reinterpret_cast<void*>(&H_VAlloc), reinterpret_cast<void**>(&g_origVAlloc)},
        {"virtual_mempool::init",
         "6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 53 55 56 57 A1 ?? ?? ?? ?? 33 C4 50 8D 44 24 14 64 A3 00 00 00 "
         "00 8B F1 8B 6C 24 34 33 DB 3B EB 75 05 BD 00 10 00 00",
         7, kSehLead, sizeof(kSehLead), reinterpret_cast<void*>(&H_VInit), reinterpret_cast<void**>(&g_origVInit)},
        {"virtual_mempool::rollback",
         "6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 51 53 56 57 A1 ?? ?? ?? ?? 33 C4 50 8D 44 24 14 64 A3 00 00 00 "
         "00 8B F9 8A 47 04 3C 01 74 0B 8B 17 8B 42 04 FF D0 84 C0 75 17 32 C0",
         7, kSehLead, sizeof(kSehLead), reinterpret_cast<void*>(&H_Rollback),
         reinterpret_cast<void**>(&g_origRollback)},
        {"static_mempool_base::alloc",
         "55 8B EC 83 E4 C0 83 EC 34 53 56 8B F1 8A 46 04 3C 01 57 0F 84 89 00 00 00 8B 16 8B 42 04 FF D0", 6,
         kStaticLead, sizeof(kStaticLead), reinterpret_cast<void*>(&H_SAlloc), reinterpret_cast<void**>(&g_origSAlloc)},
    };
    int missing = 0, tried = 0;
    for (int i = 0; i < 4; ++i) {
        const Site& s = sites[i];
        if (g_siteDone[i]) continue;
        ++tried;
        uint8_t pat[96];
        char mask[97];
        size_t n = mem_track_rules::ParseAob(s.aob, pat, mask, sizeof(pat));
        int hits = 0;
        uintptr_t fn = n ? patch::FindUnique("MemTrack", s.name, pat, mask, n, &hits, !laterPhase) : 0;
        if (!fn) {
            if (hits == 0 && !laterPhase) {
                ++missing;  // codigo ainda cifrado (ou exe diferente): a fase 2 confere
                continue;
            }
            LOG_W("[MemTrack] %s: assinatura encontrada %d vezes (esperado 1); ponto ignorado", s.name, hits);
            g_siteDone[i] = true;  // nao tenta de novo
            continue;
        }
        g_siteDone[i] = true;
        if (std::memcmp(reinterpret_cast<const void*>(fn), s.lead, s.leadLen) != 0) {
            LOG_W("[MemTrack] %s em 0x%08X: inicio diferente do esperado; ponto ignorado", s.name,
                  static_cast<uint32_t>(fn));
            continue;
        }
        if (!patch::Detour("MemTrack", s.name, fn, s.len, s.hook, s.orig)) {
            LOG_W("[MemTrack] %s em 0x%08X: desvio nao instalado; ponto ignorado", s.name, static_cast<uint32_t>(fn));
            continue;
        }
        ++g_hooks;
        LOG_I("[MemTrack] %s em 0x%08X: medindo", s.name, static_cast<uint32_t>(fn));
    }
    if (!tried) return;
    if (missing)
        LOG_I("[MemTrack] %d ponto(s) sem assinatura no DllMain (codigo do exe ainda cifrado?); nova tentativa na fase 2",
              missing);
    else
        LOG_I("[MemTrack] %d de 4 pontos instalados (%s); relatorio a cada %d s em sr2fix.log e sr2fix_memtrack.csv",
              g_hooks, laterPhase ? "fase 2" : "fase 1", g_intervalSec);
}

void InstallHooks() {
    if (!g_enabled) return;  // MemTrack=0: nenhuma assinatura procurada, nenhum byte alterado
    TryInstall(false);
}

void Start() {
    if (!g_enabled) return;
    TryInstall(true);  // so os pontos que faltaram na fase 1
    DWORD end = NowMs() + kLoadGraceMs;
    InterlockedExchange(&g_loadEndMs, static_cast<LONG>(end ? end : 1));
    HANDLE t = CreateThread(nullptr, 0, Thread, nullptr, 0, nullptr);
    if (t) {
        SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL);
        CloseHandle(t);
    }
}

void LogTotals() {
    if (!g_enabled || !g_started || g_inReport) return;
    Report(true);
}

}  // namespace mem_track
}  // namespace sr2fix
