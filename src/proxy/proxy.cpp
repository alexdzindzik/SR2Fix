// Proxy de dinput8.dll: repassa as 6 funcoes para o dinput8.dll real do Windows.
#include <windows.h>

#include <string>

#include "core/init.h"
#include "core/log.h"
#include "fixes/kbm_watch.h"

namespace {

HMODULE RealDinput8() {
    static HMODULE s_real = nullptr;
    if (s_real) return s_real;
    wchar_t sys[MAX_PATH];
    UINT n = GetSystemDirectoryW(sys, MAX_PATH);  // em processo 32-bit o Windows redireciona para SysWOW64
    std::wstring path = std::wstring(sys, n) + L"\\dinput8.dll";
    HMODULE h = LoadLibraryW(path.c_str());
    if (!h) {
        LOG_E("Nao foi possivel carregar o dinput8.dll do sistema (%lu)", GetLastError());
        return nullptr;
    }
    if (InterlockedCompareExchangePointer(reinterpret_cast<PVOID*>(&s_real), h, nullptr) != nullptr)
        FreeLibrary(h);  // outra thread chegou antes
    else
        LOG_I("dinput8.dll do sistema carregado em 0x%p", h);
    return s_real;
}

FARPROC Real(const char* name) {
    HMODULE h = RealDinput8();
    FARPROC p = h ? GetProcAddress(h, name) : nullptr;
    if (!p) LOG_E("Export %s nao encontrado no dinput8.dll do sistema", name);
    return p;
}

}  // namespace

extern "C" {

HRESULT WINAPI proxy_DirectInput8Create(HINSTANCE inst, DWORD version, const void* riid, void** out, void* outer) {
    sr2fix::RunPhase2("DirectInput8Create");
    typedef HRESULT(WINAPI * Fn)(HINSTANCE, DWORD, const void*, void**, void*);
    auto fn = reinterpret_cast<Fn>(Real("DirectInput8Create"));
    HRESULT hr = fn ? fn(inst, version, riid, out, outer) : E_FAIL;
    if (SUCCEEDED(hr) && out && *out && !outer) sr2fix::kbm_watch::OnDirectInput(*out);
    LOG_I("DirectInput8Create(versao 0x%04lX) repassado -> 0x%08lX", version, static_cast<unsigned long>(hr));
    return hr;
}

HRESULT WINAPI proxy_DllCanUnloadNow() {
    typedef HRESULT(WINAPI * Fn)();
    auto fn = reinterpret_cast<Fn>(Real("DllCanUnloadNow"));
    return fn ? fn() : S_FALSE;
}

HRESULT WINAPI proxy_DllGetClassObject(const void* clsid, const void* iid, void** out) {
    typedef HRESULT(WINAPI * Fn)(const void*, const void*, void**);
    auto fn = reinterpret_cast<Fn>(Real("DllGetClassObject"));
    return fn ? fn(clsid, iid, out) : E_FAIL;
}

HRESULT WINAPI proxy_DllRegisterServer() {
    typedef HRESULT(WINAPI * Fn)();
    auto fn = reinterpret_cast<Fn>(Real("DllRegisterServer"));
    return fn ? fn() : E_FAIL;
}

HRESULT WINAPI proxy_DllUnregisterServer() {
    typedef HRESULT(WINAPI * Fn)();
    auto fn = reinterpret_cast<Fn>(Real("DllUnregisterServer"));
    return fn ? fn() : E_FAIL;
}

const void* WINAPI proxy_GetdfDIJoystick() {
    typedef const void*(WINAPI * Fn)();
    auto fn = reinterpret_cast<Fn>(Real("GetdfDIJoystick"));
    return fn ? fn() : nullptr;
}

}  // extern "C"
