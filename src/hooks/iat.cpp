#include "hooks/iat.h"

#include <cstring>

namespace sr2fix {
namespace {

// Retorna o slot da IAT que corresponde a dll!func, ou nullptr.
void** FindIatSlot(HMODULE module, const char* dllName, const char* funcName) {
    if (!module) return nullptr;
    auto base = reinterpret_cast<BYTE*>(module);
    auto dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    auto nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress || !dir.Size) return nullptr;

    HMODULE target = GetModuleHandleA(dllName);
    void* targetAddr = target ? reinterpret_cast<void*>(GetProcAddress(target, funcName)) : nullptr;

    for (auto imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); imp->Name; ++imp) {
        if (_stricmp(reinterpret_cast<const char*>(base + imp->Name), dllName) != 0) continue;
        auto iat = reinterpret_cast<IMAGE_THUNK_DATA*>(base + imp->FirstThunk);
        auto names = imp->OriginalFirstThunk ? reinterpret_cast<IMAGE_THUNK_DATA*>(base + imp->OriginalFirstThunk)
                                             : nullptr;
        for (size_t i = 0; iat[i].u1.Function; ++i) {
            if (names && !IMAGE_SNAP_BY_ORDINAL(names[i].u1.Ordinal)) {
                auto byName = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names[i].u1.AddressOfData);
                if (std::strcmp(reinterpret_cast<const char*>(byName->Name), funcName) == 0)
                    return reinterpret_cast<void**>(&iat[i].u1.Function);
            } else if (targetAddr && reinterpret_cast<void*>(iat[i].u1.Function) == targetAddr) {
                return reinterpret_cast<void**>(&iat[i].u1.Function);
            }
        }
    }
    return nullptr;
}

}  // namespace

bool HookIat(HMODULE module, const char* dllName, const char* funcName, void* hook, void** original) {
    void** slot = FindIatSlot(module, dllName, funcName);
    if (!slot) return false;
    if (*slot == hook) return true;  // idempotente
    DWORD oldProt = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProt)) return false;
    if (original) InterlockedExchangePointer(original, *slot);  // antes da troca: outra thread pode entrar no hook ja
    InterlockedExchangePointer(slot, hook);
    VirtualProtect(slot, sizeof(void*), oldProt, &oldProt);
    return true;
}

bool IatPointsTo(HMODULE module, const char* dllName, const char* funcName, void* hook) {
    void** slot = FindIatSlot(module, dllName, funcName);
    return slot && *slot == hook;
}

}  // namespace sr2fix
