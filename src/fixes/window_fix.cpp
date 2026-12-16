#include "fixes/window_fix.h"

#include <cwchar>

#include "core/log.h"
#include "util/sysinfo.h"

namespace sr2fix {
namespace window_fix {
namespace {

bool g_enabled = false;
int g_wantedMonitor = 0;
HWND g_hwnd = nullptr;
RECT g_target{};          // retangulo do monitor escolhido (coordenadas da area de trabalho virtual)
WNDPROC g_origProc = nullptr;
bool g_unicode = true;
volatile LONG g_active = 1;
const DWORD kBorderless = WS_POPUP | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN;

BOOL CALLBACK CollectMonitor(HMONITOR mon, HDC, LPRECT, LPARAM param) {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi))
        reinterpret_cast<std::vector<MonitorDesc>*>(param)->push_back(
            {mi.szDevice, mi.rcMonitor, (mi.dwFlags & MONITORINFOF_PRIMARY) != 0});
    return TRUE;
}

void ApplyWindowStyle() {
    if (!g_hwnd) return;
    SetWindowLongW(g_hwnd, GWL_STYLE, static_cast<LONG>(kBorderless));
    LONG ex = GetWindowLongW(g_hwnd, GWL_EXSTYLE);
    ex &= ~(WS_EX_TOPMOST | WS_EX_DLGMODALFRAME | WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_STATICEDGE);
    SetWindowLongW(g_hwnd, GWL_EXSTYLE, ex);
    SetWindowPos(g_hwnd, HWND_NOTOPMOST, g_target.left, g_target.top, g_target.right - g_target.left,
                 g_target.bottom - g_target.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_NOACTIVATE);
}

void UpdateCursorClip() {
    // Prende o cursor na janela so enquanto o jogo esta em foco (evita o mouse fugir para o outro monitor).
    if (g_active && g_hwnd && GetForegroundWindow() == g_hwnd) ClipCursor(&g_target);
    else ClipCursor(nullptr);
}

LRESULT CALLBACK BorderlessProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_WINDOWPOSCHANGING: {
            // O jogo (ou o D3D) tenta mover/redimensionar: mantem no retangulo do monitor.
            auto wpos = reinterpret_cast<WINDOWPOS*>(lp);
            if (!IsIconic(hwnd)) {
                wpos->x = g_target.left;
                wpos->y = g_target.top;
                wpos->cx = g_target.right - g_target.left;
                wpos->cy = g_target.bottom - g_target.top;
                wpos->flags &= ~(SWP_NOMOVE | SWP_NOSIZE);
            }
            break;
        }
        case WM_STYLECHANGING:
            if (wp == static_cast<WPARAM>(GWL_STYLE)) reinterpret_cast<STYLESTRUCT*>(lp)->styleNew = kBorderless;
            break;
        case WM_ACTIVATEAPP:
            InterlockedExchange(&g_active, wp ? 1 : 0);
            LOG_I("[Window] WM_ACTIVATEAPP %s", wp ? "(jogo em foco)" : "(Alt+Tab: jogo perdeu o foco)");
            UpdateCursorClip();
            break;
        case WM_ACTIVATE:
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            UpdateCursorClip();
            break;
        case WM_SYSCOMMAND:
            // Borderless nao precisa minimizar no Alt+Tab; minimizar e o que costuma derrubar o device.
            if ((wp & 0xFFF0) == SC_MINIMIZE && !g_active) {
                LOG_I("[Window] Minimizar ao perder o foco bloqueado");
                return 0;
            }
            break;
        case WM_DESTROY:
            ClipCursor(nullptr);
            break;
        default:
            break;
    }
    return g_unicode ? CallWindowProcW(g_origProc, hwnd, msg, wp, lp) : CallWindowProcA(g_origProc, hwnd, msg, wp, lp);
}

void ForceWindowedParams(D3DPRESENT_PARAMETERS* pp) {
    pp->Windowed = TRUE;
    pp->FullScreen_RefreshRateInHz = 0;
    if (g_hwnd && !pp->hDeviceWindow) pp->hDeviceWindow = g_hwnd;
}

}  // namespace

int DisplayNumber(const std::wstring& device) {
    const wchar_t* key = L"DISPLAY";
    size_t p = device.find(key);
    if (p == std::wstring::npos) return 0;
    return _wtoi(device.c_str() + p + wcslen(key));
}

int PickMonitor(const std::vector<MonitorDesc>& monitors, int wanted, int fallbackIndex) {
    if (wanted > 0)
        for (size_t i = 0; i < monitors.size(); ++i)
            if (DisplayNumber(monitors[i].device) == wanted) return static_cast<int>(i);
    if (fallbackIndex >= 0 && fallbackIndex < static_cast<int>(monitors.size())) return fallbackIndex;
    for (size_t i = 0; i < monitors.size(); ++i)
        if (monitors[i].primary) return static_cast<int>(i);
    return monitors.empty() ? -1 : 0;
}

void Configure(bool enabled, int monitor) {
    g_enabled = enabled;
    g_wantedMonitor = monitor;
}

bool Enabled() { return g_enabled; }

void BeforeCreateDevice(IDirect3D9* d3d, UINT* adapter, HWND focus, D3DPRESENT_PARAMETERS* pp) {
    if (!g_enabled || !pp) return;
    g_hwnd = pp->hDeviceWindow ? pp->hDeviceWindow : focus;
    if (!g_hwnd) { LOG_W("[Window] CreateDevice sem janela; borderless nao aplicado"); return; }

    std::vector<MonitorDesc> mons;
    EnumDisplayMonitors(nullptr, nullptr, CollectMonitor, reinterpret_cast<LPARAM>(&mons));
    HMONITOR cur = MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXW curInfo{};
    curInfo.cbSize = sizeof(curInfo);
    GetMonitorInfoW(cur, &curInfo);
    int fallback = -1;
    for (size_t i = 0; i < mons.size(); ++i) if (mons[i].device == curInfo.szDevice) fallback = static_cast<int>(i);
    int idx = PickMonitor(mons, g_wantedMonitor, fallback);
    if (idx < 0) { LOG_W("[Window] Nenhum monitor encontrado"); return; }
    if (g_wantedMonitor > 0 && DisplayNumber(mons[idx].device) != g_wantedMonitor)
        LOG_W("[Window] Monitor=%d nao existe; usando %s", g_wantedMonitor, Narrow(mons[idx].device).c_str());
    g_target = mons[idx].rect;

    // Usa o adaptador D3D ligado a esse monitor (evita copia entre adaptadores a cada quadro).
    HMONITOR targetMon = MonitorFromRect(&g_target, MONITOR_DEFAULTTOPRIMARY);
    if (d3d && adapter) {
        for (UINT a = 0; a < d3d->GetAdapterCount(); ++a) {
            if (d3d->GetAdapterMonitor(a) == targetMon) {
                if (a != *adapter) LOG_I("[Window] Adaptador D3D trocado de %u para %u", *adapter, a);
                *adapter = a;
                break;
            }
        }
    }

    if (!g_origProc) {
        // Mantem a janela ANSI ou Unicode como o jogo a criou (nao muda a traducao de WM_CHAR/IME).
        g_unicode = IsWindowUnicode(g_hwnd) != FALSE;
        LONG_PTR proc = reinterpret_cast<LONG_PTR>(&BorderlessProc);
        g_origProc = reinterpret_cast<WNDPROC>(g_unicode ? SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, proc)
                                                         : SetWindowLongPtrA(g_hwnd, GWLP_WNDPROC, proc));
    }
    ApplyWindowStyle();
    ForceWindowedParams(pp);
    LOG_I("[Window] Borderless em %s: %ldx%ld em (%ld,%ld); backbuffer do jogo %ux%u (o D3D escala para a janela)",
          Narrow(mons[idx].device).c_str(), g_target.right - g_target.left, g_target.bottom - g_target.top,
          g_target.left, g_target.top, pp->BackBufferWidth, pp->BackBufferHeight);
}

void BeforeReset(D3DPRESENT_PARAMETERS* pp) {
    if (!g_enabled || !pp || !g_hwnd) return;
    ForceWindowedParams(pp);
    ApplyWindowStyle();
}

}  // namespace window_fix
}  // namespace sr2fix
