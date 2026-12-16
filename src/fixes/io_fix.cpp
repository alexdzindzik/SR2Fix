#include "fixes/io_fix.h"

#include <windows.h>

#include <cstring>
#include <intrin.h>

#include <unordered_map>

#include "core/log.h"
#include "fixes/io_rules.h"
#include "hooks/caller.h"
#include "hooks/iat.h"

namespace sr2fix {

thread_local void* t_gameCaller = nullptr;
thread_local void* t_outerCaller = nullptr;

namespace io_fix {
namespace {

bool g_enabled = false;
bool g_closeEv = false;
bool g_cached = false;       // abrir os pacotes sempre com o cache do Windows
volatile LONG g_uncachedFixed = 0;

typedef HANDLE(WINAPI* CreateFileAFn)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
typedef HANDLE(WINAPI* CreateEventWFn)(LPSECURITY_ATTRIBUTES, BOOL, BOOL, LPCWSTR);
typedef BOOL(WINAPI* CloseHandleFn)(HANDLE);
CreateFileAFn o_CreateFileA = nullptr;
CreateEventWFn o_CreateEventW = nullptr;
CloseHandleFn o_CloseHandle = nullptr;

struct LastOpen {
    HANDLE file;
    uintptr_t ret;
};
thread_local LastOpen t_last{nullptr, 0};

SRWLOCK g_lock = SRWLOCK_INIT;
std::unordered_map<HANDLE, HANDLE>* g_fileEvent = nullptr;  // arquivo -> evento do jogo
volatile LONG g_paired = 0, g_closed = 0;
volatile LONG g_opens = 0;
volatile LONG64 g_openTicks = 0;  // tempo total dentro de CreateFileA (medida para decidir se vale manter arquivos abertos)

HANDLE WINAPI H_CreateFileA(LPCSTR name, DWORD a, DWORD s, LPSECURITY_ATTRIBUTES sa, DWORD c, DWORD fl, HANDLE t) {
    void* ret = GameReturn(_ReturnAddress());
    t_gameCaller = ret;
    LARGE_INTEGER t0, t1;
    QueryPerformanceCounter(&t0);
    // O jogo abre os pacotes que le em modo assincrono com FILE_FLAG_NO_BUFFERING. Abrir um arquivo assim faz o
    // Windows jogar fora o cache daquele arquivo, e o pre-carregamento se perde. Tiramos so esse flag; o modo
    // assincrono (OVERLAPPED) continua. Leitura com cache aceita os mesmos offsets e tamanhos alinhados.
    DWORD askedFl = fl;
    // FILE_FLAG_SEQUENTIAL_SCAN tambem sai: paginas lidas por um handle sequencial vao para o cache com prioridade
    // baixa e, com a RAM cheia, sao as primeiras descartadas (medido em 11/12: pacotes frios a cada sessao).
    if (g_cached && name && (fl & (FILE_FLAG_NO_BUFFERING | FILE_FLAG_SEQUENTIAL_SCAN))) {
        size_t n = strlen(name);
        if (n > 7 && _stricmp(name + n - 7, ".vpp_pc") == 0) {
            if (fl & FILE_FLAG_NO_BUFFERING) InterlockedIncrement(&g_uncachedFixed);
            fl &= ~static_cast<DWORD>(FILE_FLAG_NO_BUFFERING | FILE_FLAG_SEQUENTIAL_SCAN);
        }
    }
    HANDLE h = o_CreateFileA(name, a, s, sa, c, fl, t);
    QueryPerformanceCounter(&t1);
    t_gameCaller = nullptr;
    // Diagnostico (para o pre-carregamento): como o jogo abre os pacotes .vpp_pc. Uma linha por combinacao de
    // pacote e flags (ate 64), para ver se algum e aberto sem cache (o que esvazia o cache daquele arquivo).
    if (name) {
        size_t n = strlen(name);
        if (n > 7 && _stricmp(name + n - 7, ".vpp_pc") == 0) {
            static SRWLOCK s_lock = SRWLOCK_INIT;
            static uint32_t s_seen[64];
            static int s_count = 0;
            uint32_t key = askedFl ^ (a * 31u) ^ (c * 131u);
            for (const char* q = name; *q; ++q) key = key * 16777619u ^ static_cast<uint8_t>(*q | 0x20);
            bool isNew = false;
            AcquireSRWLockExclusive(&s_lock);
            int i = 0;
            while (i < s_count && s_seen[i] != key) ++i;
            if (i == s_count && s_count < 64) { s_seen[s_count++] = key; isNew = true; }
            ReleaseSRWLockExclusive(&s_lock);
            if (isNew)
                LOG_I("[IoFix] Jogo abriu %s (acesso 0x%08lX, modo %lu, flags 0x%08lX%s)", name, a, c, askedFl,
                      !(askedFl & FILE_FLAG_NO_BUFFERING) ? ", com cache do Windows"
                      : (fl & FILE_FLAG_NO_BUFFERING) ? ", SEM cache do Windows" : ", pedia SEM cache; aberto COM cache");
        }
    }
    InterlockedIncrement(&g_opens);
    InterlockedAdd64(&g_openTicks, t1.QuadPart - t0.QuadPart);
    t_last = {h != INVALID_HANDLE_VALUE ? h : nullptr, reinterpret_cast<uintptr_t>(ret)};
    return h;
}

// O jogo cria um evento logo depois de abrir cada arquivo assincrono e nunca o fecha. Se o par bater (mesma thread, mesmo
// trecho de codigo), o evento fica associado ao arquivo.
HANDLE WINAPI H_CreateEventW(LPSECURITY_ATTRIBUTES sa, BOOL manual, BOOL initial, LPCWSTR name) {
    void* ret = GameReturn(_ReturnAddress());
    t_gameCaller = ret;
    HANDLE ev = o_CreateEventW(sa, manual, initial, name);
    t_gameCaller = nullptr;
    if (g_closeEv && ev && t_last.file &&
        io_rules::IsFileEvent(t_last.ret, reinterpret_cast<uintptr_t>(ret), sa != nullptr, manual != FALSE,
                              initial != FALSE, name != nullptr)) {
        AcquireSRWLockExclusive(&g_lock);
        (*g_fileEvent)[t_last.file] = ev;
        ReleaseSRWLockExclusive(&g_lock);
        if (InterlockedIncrement(&g_paired) == 1)
            LOG_I("[IoFix] Primeiro evento de arquivo assincrono identificado (criado em 0x%p); sera fechado junto com o arquivo",
                  ret);
    }
    t_last.file = nullptr;
    return ev;
}

// Ao fechar o arquivo, fecha junto o evento associado, fora do lock.
BOOL WINAPI H_CloseHandle(HANDLE h) {
    t_gameCaller = _ReturnAddress();
    BOOL ok = o_CloseHandle(h);
    t_gameCaller = nullptr;
    HANDLE ev = nullptr;
    AcquireSRWLockExclusive(&g_lock);
    auto it = g_fileEvent->find(h);
    if (it != g_fileEvent->end()) {
        ev = it->second;
        g_fileEvent->erase(it);
    }
    ReleaseSRWLockExclusive(&g_lock);
    if (ev && o_CloseHandle(ev)) InterlockedIncrement(&g_closed);
    return ok;
}

}  // namespace

void Configure(bool closeFileEvents, bool cachedPackages) {
    g_enabled = closeFileEvents || cachedPackages;
    g_cached = cachedPackages;
    g_closeEv = closeFileEvents;
}

void InstallHooks() {
    if (!g_enabled) return;
    g_fileEvent = new std::unordered_map<HANDLE, HANDLE>();  // nunca liberado: hooks vivem ate o fim do processo
    HMODULE exe = GetModuleHandleW(nullptr);
    void* orig = nullptr;
    bool f = HookIat(exe, "KERNEL32.dll", "CreateFileA", reinterpret_cast<void*>(&H_CreateFileA), &orig);
    if (f) o_CreateFileA = reinterpret_cast<CreateFileAFn>(orig);
    orig = nullptr;
    bool e = HookIat(exe, "KERNEL32.dll", "CreateEventW", reinterpret_cast<void*>(&H_CreateEventW), &orig);
    if (e) o_CreateEventW = reinterpret_cast<CreateEventWFn>(orig);
    orig = nullptr;
    bool c = HookIat(exe, "KERNEL32.dll", "CloseHandle", reinterpret_cast<void*>(&H_CloseHandle), &orig);
    if (c) o_CloseHandle = reinterpret_cast<CloseHandleFn>(orig);
    LOG_I("[IoFix] Fechar eventos de arquivos assincronos: CreateFileA %s, CreateEventW %s, CloseHandle %s",
          f ? "ok" : "FALHOU", e ? "ok" : "FALHOU", c ? "ok" : "FALHOU");
}

void LogTotals() {
    if (!g_enabled) return;
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    LOG_I("[IoFix] Resumo: %ld eventos de arquivo identificados, %ld fechados junto com o arquivo; %ld aberturas de "
          "arquivo levaram %.0f ms no total",
          g_paired, g_closed, g_opens, static_cast<double>(g_openTicks) * 1000.0 / f.QuadPart);
}

}  // namespace io_fix
}  // namespace sr2fix
