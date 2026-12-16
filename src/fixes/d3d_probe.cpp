#include "fixes/d3d_probe.h"

#include <d3d9.h>
#include <intrin.h>

#include "core/log.h"
#include "fixes/camera_fix.h"
#include "fixes/color_grade.h"
#include "fixes/frame_limiter.h"
#include "fixes/mem_diag.h"
#include "fixes/overlay.h"
#include "fixes/screenshot.h"
#include "fixes/sim_stats.h"
#include "fixes/anim_guard.h"
#include "fixes/post_fx.h"
#include "fixes/shadow_fix.h"
#include "fixes/frame_trace.h"
#include "fixes/font_hd.h"
#include "fixes/ssao.h"
#include "fixes/timing_probe.h"
#include "fixes/window_fix.h"

namespace sr2fix {
namespace d3d_probe {
namespace {

// Indices da vtable segundo a ordem dos metodos em d3d9.h (ABI COM publica).
const int kD3D9_GetAdapterModeCount = 6;
const int kD3D9_GetAdapterDisplayMode = 8;
const int kD3D9_CheckDeviceType = 9;
const int kD3D9_EnumAdapterModes = 7;
const int kD3D9_CreateDevice = 16;
const int kDevice_Reset = 16;
const int kDevice_Present = 17;

typedef HRESULT(STDMETHODCALLTYPE* CreateDeviceFn)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD,
                                                   D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
typedef HRESULT(STDMETHODCALLTYPE* PresentFn)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
typedef HRESULT(STDMETHODCALLTYPE* ResetFn)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);

typedef UINT(STDMETHODCALLTYPE* GetAdapterModeCountFn)(IDirect3D9*, UINT, D3DFORMAT);
typedef HRESULT(STDMETHODCALLTYPE* EnumAdapterModesFn)(IDirect3D9*, UINT, D3DFORMAT, UINT, D3DDISPLAYMODE*);
GetAdapterModeCountFn o_GetAdapterModeCount = nullptr;
EnumAdapterModesFn o_EnumAdapterModes = nullptr;
volatile LONG g_modeLogs = 0;
CreateDeviceFn o_CreateDevice = nullptr;
PresentFn o_Present = nullptr;
ResetFn o_Reset = nullptr;
bool g_measure = false;

// Troca um metodo na vtable do objeto COM. O original e guardado antes da troca: outra thread pode chamar logo em seguida.
bool PatchVtable(void* obj, int index, void* hook, void** orig) {
    void** vt = *static_cast<void***>(obj);
    if (vt[index] == hook) return true;
    DWORD old = 0;
    if (!VirtualProtect(&vt[index], sizeof(void*), PAGE_READWRITE, &old)) return false;
    if (!*orig) *orig = vt[index];
    vt[index] = hook;
    VirtualProtect(&vt[index], sizeof(void*), old, &old);
    return true;
}

void LogParams(const char* what, const D3DPRESENT_PARAMETERS* pp) {
    if (!pp) return;
    LOG_I("[D3D] %s: %ux%u, formato %d, buffers %u, %s, refresh %u Hz, PresentationInterval 0x%08lX, "
          "SwapEffect %d, MultiSample %d, flags 0x%08lX, janela 0x%p",
          what, pp->BackBufferWidth, pp->BackBufferHeight, pp->BackBufferFormat, pp->BackBufferCount,
          pp->Windowed ? "JANELA" : "TELA CHEIA", pp->FullScreen_RefreshRateInHz, pp->PresentationInterval,
          pp->SwapEffect, pp->MultiSampleType, pp->Flags, pp->hDeviceWindow);
}

// Uma vez por quadro, na thread de render. A ordem importa: cor, foto, painel e so entao a espera do limitador.
HRESULT STDMETHODCALLTYPE H_Present(IDirect3DDevice9* dev, const RECT* a, const RECT* b, HWND w, const RGNDATA* r) {
    camera_fix::OnFrame();
    color_grade::OnPresent(dev);
    screenshot::OnPresent(dev);
    overlay::OnPresent(dev);  // depois da cor e da captura: o painel nao sai tingido nem nas fotos do fix
    frame_trace::OnPresent();
    frame_limiter::BeforePresent();
    sim_stats::OnPresent();
    anim_guard::OnPresent();
    mem_diag::OnPresent();
    if (g_measure) timing_probe::OnFramePresented();
    return o_Present(dev, a, b, w, r);
}

// O Reset falha se sobrar recurso em D3DPOOL_DEFAULT: cada modulo solta os seus antes.
HRESULT STDMETHODCALLTYPE H_Reset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* pp) {
    LogParams("Reset pedido", pp);
    window_fix::BeforeReset(pp);
    color_grade::OnReset();
    ssao::OnReset();
    overlay::OnReset();
    if (window_fix::Enabled()) LogParams("Reset enviado", pp);
    HRESULT hr = o_Reset(dev, pp);
    LOG_I("[D3D] Reset -> 0x%08lX", static_cast<unsigned long>(hr));
    return hr;
}

typedef HRESULT(STDMETHODCALLTYPE* GetAdapterDisplayModeFn)(IDirect3D9*, UINT, D3DDISPLAYMODE*);
typedef HRESULT(STDMETHODCALLTYPE* CheckDeviceTypeFn)(IDirect3D9*, UINT, D3DDEVTYPE, D3DFORMAT, D3DFORMAT, BOOL);
GetAdapterDisplayModeFn o_GetAdapterDisplayMode = nullptr;
CheckDeviceTypeFn o_CheckDeviceType = nullptr;

HRESULT STDMETHODCALLTYPE H_GetAdapterDisplayMode(IDirect3D9* d3d, UINT adapter, D3DDISPLAYMODE* out) {
    HRESULT hr = o_GetAdapterDisplayMode(d3d, adapter, out);
    if (InterlockedIncrement(&g_modeLogs) <= 600)
        LOG_D("[D3D] GetAdapterDisplayMode(%u) -> %ux%u %u Hz formato %d (chamador 0x%p)", adapter, out ? out->Width : 0,
              out ? out->Height : 0, out ? out->RefreshRate : 0, out ? out->Format : 0, _ReturnAddress());
    return hr;
}

HRESULT STDMETHODCALLTYPE H_CheckDeviceType(IDirect3D9* d3d, UINT adapter, D3DDEVTYPE t, D3DFORMAT f1, D3DFORMAT f2, BOOL win) {
    HRESULT hr = o_CheckDeviceType(d3d, adapter, t, f1, f2, win);
    if (InterlockedIncrement(&g_modeLogs) <= 600)
        LOG_D("[D3D] CheckDeviceType(%u, %d, %d, %d, janela %d) -> 0x%08lX (chamador 0x%p)", adapter, t, f1, f2, win,
              static_cast<unsigned long>(hr), _ReturnAddress());
    return hr;
}

UINT STDMETHODCALLTYPE H_GetAdapterModeCount(IDirect3D9* d3d, UINT adapter, D3DFORMAT fmt) {
    UINT n = o_GetAdapterModeCount(d3d, adapter, fmt);
    LOG_I("[D3D] GetAdapterModeCount(adaptador %u, formato %d) -> %u (chamador 0x%p)", adapter, fmt, n, _ReturnAddress());
    return n;
}

HRESULT STDMETHODCALLTYPE H_EnumAdapterModes(IDirect3D9* d3d, UINT adapter, D3DFORMAT fmt, UINT mode, D3DDISPLAYMODE* out) {
    HRESULT hr = o_EnumAdapterModes(d3d, adapter, fmt, mode, out);
    if (InterlockedIncrement(&g_modeLogs) <= 600)
        LOG_D("[D3D] EnumAdapterModes(%u, %d, %u) -> %ux%u %u Hz (chamador 0x%p)", adapter, fmt, mode,
              out ? out->Width : 0, out ? out->Height : 0, out ? out->RefreshRate : 0, _ReturnAddress());
    return hr;
}

// Ajusta janela e flags antes de criar o device e, com ele pronto, instala os desvios de cada modulo grafico.
HRESULT STDMETHODCALLTYPE H_CreateDevice(IDirect3D9* d3d, UINT adapter, D3DDEVTYPE type, HWND focus, DWORD flags,
                                         D3DPRESENT_PARAMETERS* pp, IDirect3DDevice9** out) {
    LOG_I("[D3D] CreateDevice: adaptador %u, tipo %d, janela de foco 0x%p, flags 0x%08lX", adapter, type, focus, flags);
    LogParams("CreateDevice pedido", pp);
    window_fix::BeforeCreateDevice(d3d, &adapter, focus, pp);
    color_grade::AdjustCreateFlags(&flags);
    overlay::AdjustCreateFlags(&flags);
    if (window_fix::Enabled()) LogParams("CreateDevice enviado", pp);
    HRESULT hr = o_CreateDevice(d3d, adapter, type, focus, flags, pp, out);
    LOG_I("[D3D] CreateDevice -> 0x%08lX, device 0x%p", static_cast<unsigned long>(hr), out ? *out : nullptr);
    if (SUCCEEDED(hr) && out && *out) {
        bool p = PatchVtable(*out, kDevice_Present, reinterpret_cast<void*>(&H_Present), reinterpret_cast<void**>(&o_Present));
        bool r = PatchVtable(*out, kDevice_Reset, reinterpret_cast<void*>(&H_Reset), reinterpret_cast<void**>(&o_Reset));
        LOG_I("[D3D] Hooks de vtable: Present %s, Reset %s", p ? "ok" : "FALHOU", r ? "ok" : "FALHOU");
        shadow_fix::OnDeviceCreated(*out);
        frame_trace::OnDeviceCreated(*out);
        ssao::OnDeviceCreated(*out);
        font_hd::OnDeviceCreated(*out);
        post_fx::OnDeviceCreated(*out);
    }
    return hr;
}

}  // namespace

void Configure(bool measure) { g_measure = measure; }

void OnDirect3DCreated(void* d3d9) {
    if (!d3d9) return;
    bool ok = PatchVtable(d3d9, kD3D9_CreateDevice, reinterpret_cast<void*>(&H_CreateDevice),
                          reinterpret_cast<void**>(&o_CreateDevice));
    LOG_I("[D3D] Hook IDirect3D9::CreateDevice: %s", ok ? "ok" : "FALHOU");
    PatchVtable(d3d9, kD3D9_GetAdapterModeCount, reinterpret_cast<void*>(&H_GetAdapterModeCount),
                reinterpret_cast<void**>(&o_GetAdapterModeCount));
    PatchVtable(d3d9, kD3D9_EnumAdapterModes, reinterpret_cast<void*>(&H_EnumAdapterModes),
                reinterpret_cast<void**>(&o_EnumAdapterModes));
    PatchVtable(d3d9, kD3D9_GetAdapterDisplayMode, reinterpret_cast<void*>(&H_GetAdapterDisplayMode),
                reinterpret_cast<void**>(&o_GetAdapterDisplayMode));
    PatchVtable(d3d9, kD3D9_CheckDeviceType, reinterpret_cast<void*>(&H_CheckDeviceType),
                reinterpret_cast<void**>(&o_CheckDeviceType));
}

}  // namespace d3d_probe
}  // namespace sr2fix
