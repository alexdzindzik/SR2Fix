#pragma once
#include <windows.h>
#include <d3d9.h>

#include <string>
#include <vector>

namespace sr2fix {
namespace window_fix {

struct MonitorDesc {
    std::wstring device;  // \\.\DISPLAYn
    RECT rect;
    bool primary;
};

// Numero n do nome \\.\DISPLAYn (0 se nao reconhecer). Exposto para testes.
int DisplayNumber(const std::wstring& device);
// Escolhe o monitor: wanted = n de \\.\DISPLAYn; 0 ou inexistente -> fallbackIndex (monitor da janela).
int PickMonitor(const std::vector<MonitorDesc>& monitors, int wanted, int fallbackIndex);

void Configure(bool enabled, int monitor);
bool Enabled();
// Antes do CreateDevice: escolhe adaptador/monitor, deixa a janela sem bordas e ajusta os parametros.
void BeforeCreateDevice(IDirect3D9* d3d, UINT* adapter, HWND focus, D3DPRESENT_PARAMETERS* pp);
// Antes do Reset: mantem o modo janela.
void BeforeReset(D3DPRESENT_PARAMETERS* pp);

}  // namespace window_fix
}  // namespace sr2fix
