#include "fixes/intro_skip.h"

#include <windows.h>

#include <cstring>

#include "core/log.h"
#include "hooks/iat.h"

namespace sr2fix {
namespace intro_skip {
namespace {

bool g_enabled = false;
typedef void*(__stdcall* BinkOpenFn)(const char*, unsigned);
BinkOpenFn o_BinkOpen = nullptr;

bool IsLogo(const char* name) {
    if (!name) return false;
    const char* base = name;
    for (const char* p = name; *p; ++p)
        if (*p == '/' || *p == '\\') base = p + 1;
    return _strnicmp(base, "logo_", 5) == 0;
}

void* __stdcall H_BinkOpen(const char* name, unsigned flags) {
    if (IsLogo(name)) {
        LOG_I("[Intro] Video de logo pulado: %s", name);
        SetLastError(ERROR_FILE_NOT_FOUND);
        return nullptr;
    }
    return o_BinkOpen(name, flags);
}

}  // namespace

void Configure(bool enabled) { g_enabled = enabled; }

void Start() {
    if (!g_enabled) return;
    void* orig = nullptr;
    if (!HookIat(GetModuleHandleW(nullptr), "binkw32.dll", "_BinkOpen@8", reinterpret_cast<void*>(&H_BinkOpen), &orig) ||
        !orig) {
        LOG_W("[Intro] BinkOpen nao encontrado no exe; abertura normal");
        return;
    }
    if (orig != reinterpret_cast<void*>(&H_BinkOpen)) o_BinkOpen = reinterpret_cast<BinkOpenFn>(orig);
    LOG_I("[Intro] Videos de logo da abertura serao pulados");
}

}  // namespace intro_skip
}  // namespace sr2fix
