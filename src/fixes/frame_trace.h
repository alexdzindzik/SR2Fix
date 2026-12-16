#pragma once
#include <d3d9.h>
#include <string>

namespace sr2fix {
namespace frame_trace {

// Diagnostico: grava a sequencia de um quadro (alvos, shaders, texturas de alvo, draws) em sr2fix_trace.txt
// quando existe o arquivo sr2fix_trace.req na pasta do jogo. Sem o pedido, so conta e repassa.
void Configure(const std::wstring& gameDir);
void OnDeviceCreated(IDirect3DDevice9* dev);
void OnPresent();

}  // namespace frame_trace
}  // namespace sr2fix
