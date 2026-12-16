#pragma once

namespace sr2fix {
namespace d3d_probe {

// Recebe o IDirect3D9 criado pelo jogo e intercepta CreateDevice (vtable, indice 16 do d3d9.h).
// Ao criar o device, registra os parametros de apresentacao e intercepta Present (17) e Reset (16).
// measure: conta quadros/frame time para o relatorio de timing.
void Configure(bool measure);
void OnDirect3DCreated(void* d3d9);

}  // namespace d3d_probe
}  // namespace sr2fix
