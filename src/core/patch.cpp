#include "core/patch.h"

#include <cstring>

#include "core/log.h"
#include "core/patch_rules.h"

namespace sr2fix {
namespace patch {
namespace {

struct Record {
    const char* owner;
    const char* name;
    uintptr_t addr;
    size_t n;
    uint8_t before[kMaxBytes];
    uint8_t after[kMaxBytes];
    bool active;
};

constexpr int kMaxRecords = 128;
Record g_rec[kMaxRecords];
int g_count = 0;
SRWLOCK g_lock = SRWLOCK_INIT;

bool Poke(uintptr_t addr, const uint8_t* bytes, size_t n) {
    void* p = reinterpret_cast<void*>(addr);
    DWORD old = 0;
    if (!VirtualProtect(p, n, PAGE_EXECUTE_READWRITE, &old)) return false;
    std::memcpy(p, bytes, n);
    VirtualProtect(p, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, n);
    return true;
}

}  // namespace

uintptr_t FindUnique(const char* owner, const char* name, const uint8_t* pat, const char* mask, size_t len, int* hitsOut,
                     bool missingOk) {
    HMODULE exe = GetModuleHandleW(nullptr);
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exe);
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const uint8_t*>(exe) + dos->e_lfanew);
    uintptr_t start = reinterpret_cast<uintptr_t>(exe), end = start + nt->OptionalHeader.SizeOfImage;
    uintptr_t found = 0;
    int hits = 0;
    MEMORY_BASIC_INFORMATION mbi;
    for (uintptr_t p = start; p < end && VirtualQuery(reinterpret_cast<void*>(p), &mbi, sizeof(mbi));
         p = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize) {
        if (mbi.State != MEM_COMMIT || !(mbi.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE))) continue;
        const uint8_t* b = static_cast<const uint8_t*>(mbi.BaseAddress);
        int h = 0;
        size_t off = patch_rules::FindAll(b, mbi.RegionSize, pat, mask, len, &h);
        if (h) found = reinterpret_cast<uintptr_t>(b + off), hits += h;
    }
    if (hitsOut) *hitsOut = hits;
    if (hits != 1) {
        if (hits == 0 && missingOk) return 0;
        LOG_W("[Patch] %s / %s: assinatura encontrada %d vezes (esperado 1); nada alterado", owner, name, hits);
        return 0;
    }
    return found;
}

bool Write(const char* owner, const char* name, uintptr_t addr, const void* bytes, size_t n) {
    if (!addr || !bytes || n == 0 || n > kMaxBytes) return false;
    AcquireSRWLockExclusive(&g_lock);
    bool ok = false;
    do {
        bool clash = false;
        for (int i = 0; i < g_count; ++i)
            if (g_rec[i].active && patch_rules::Overlaps(g_rec[i].addr, g_rec[i].n, addr, n)) {
                LOG_W("[Patch] %s / %s: 0x%08X ja tem o patch %s / %s; nada alterado", owner, name,
                      static_cast<unsigned>(addr), g_rec[i].owner, g_rec[i].name);
                clash = true;
            }
        if (clash) break;
        if (g_count >= kMaxRecords) {
            LOG_E("[Patch] %s / %s: tabela de patches cheia (%d); nada alterado", owner, name, kMaxRecords);
            break;
        }
        Record& r = g_rec[g_count];
        r = Record{owner, name, addr, n, {}, {}, false};
        std::memcpy(r.before, reinterpret_cast<const void*>(addr), n);
        std::memcpy(r.after, bytes, n);
        if (!Poke(addr, r.after, n)) {
            LOG_E("[Patch] %s / %s: nao foi possivel escrever em 0x%08X (erro %lu)", owner, name, static_cast<unsigned>(addr),
                  GetLastError());
            break;
        }
        r.active = true;
        ++g_count;
        char a[64], b[64];
        patch_rules::Hex(r.before, n, a, sizeof(a));
        patch_rules::Hex(r.after, n, b, sizeof(b));
        LOG_I("[Patch] %s / %s: 0x%08X  %s -> %s", owner, name, static_cast<unsigned>(addr), a, b);
        ok = true;
    } while (false);
    ReleaseSRWLockExclusive(&g_lock);
    return ok;
}

bool Detour(const char* owner, const char* name, uintptr_t fn, size_t len, void* hook, void* volatile* orig) {
    if (!fn || !hook || !orig || len < 5 || len > kMaxBytes) return false;
    uint8_t* tramp = static_cast<uint8_t*>(VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!tramp) return false;
    std::memcpy(tramp, reinterpret_cast<const void*>(fn), len);
    tramp[len] = 0xE9;  // jmp rel32 de volta para fn+len
    int32_t back = static_cast<int32_t>((fn + len) - (reinterpret_cast<uintptr_t>(tramp) + len + 5));
    std::memcpy(tramp + len + 1, &back, 4);
    DWORD old = 0;
    VirtualProtect(tramp, 32, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), tramp, 32);
    uint8_t jmp[kMaxBytes];
    std::memset(jmp, 0x90, sizeof(jmp));  // nop no resto
    jmp[0] = 0xE9;                        // jmp rel32 para o hook
    int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(hook) - (fn + 5));
    std::memcpy(jmp + 1, &rel, 4);
    InterlockedExchangePointer(orig, tramp);  // publicado antes do jmp: o hook nunca ve um ponteiro nulo
    if (!Write(owner, name, fn, jmp, len)) {
        InterlockedExchangePointer(orig, nullptr);  // o desvio nao existe, ninguem usa o trampolim
        VirtualFree(tramp, 0, MEM_RELEASE);
        return false;
    }
    return true;
}

namespace {
bool RestoreLocked(Record& r) {
    if (!r.active) return false;
    if (std::memcmp(reinterpret_cast<const void*>(r.addr), r.after, r.n) != 0) {
        LOG_W("[Patch] %s / %s: 0x%08X foi alterado por outro codigo depois do patch; nao restaurado", r.owner, r.name,
              static_cast<unsigned>(r.addr));
        return false;
    }
    if (!Poke(r.addr, r.before, r.n)) return false;
    r.active = false;
    LOG_I("[Patch] %s / %s: 0x%08X restaurado para os bytes originais", r.owner, r.name, static_cast<unsigned>(r.addr));
    return true;
}
}  // namespace

bool Restore(const char* owner, const char* name) {
    AcquireSRWLockExclusive(&g_lock);
    bool ok = false;
    for (int i = g_count - 1; i >= 0; --i)
        if (g_rec[i].active && std::strcmp(g_rec[i].owner, owner) == 0 && std::strcmp(g_rec[i].name, name) == 0) {
            ok = RestoreLocked(g_rec[i]);
            break;
        }
    ReleaseSRWLockExclusive(&g_lock);
    return ok;
}

int Count() {
    AcquireSRWLockShared(&g_lock);
    int n = 0;
    for (int i = 0; i < g_count; ++i) n += g_rec[i].active ? 1 : 0;
    ReleaseSRWLockShared(&g_lock);
    return n;
}

void LogSummary() { LOG_I("[Patch] %d patch(es) de codigo ativos em memoria; nenhum byte gravado no arquivo do exe", Count()); }

}  // namespace patch
}  // namespace sr2fix
