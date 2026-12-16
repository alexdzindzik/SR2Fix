#pragma once
#include <d3d9.h>

#include "core/config.h"

namespace sr2fix {
namespace color_grade {

// Gradacao de cor na tela inteira (estilo SR1), aplicada no Present: copia o back buffer para uma textura e
// desenha por cima um quad com o nosso pixel shader. Estado do device salvo e restaurado (state block).
void Configure(const Config& cfg);
bool Enabled();
// Ini recarregado com o jogo aberto: novos valores e liga/desliga. false = precisa reiniciar (estava desligada).
bool Reload(const Config& cfg);
// CreateDevice: tira D3DCREATE_PUREDEVICE (num device "puro" nao da para ler nem restaurar o estado do jogo).
void AdjustCreateFlags(DWORD* flags);
// Antes do Present do jogo.
void OnPresent(IDirect3DDevice9* dev);
// Antes do Reset: libera tudo que e D3DPOOL_DEFAULT e o state block (o Reset falha se sobrar algum).
void OnReset();

}  // namespace color_grade
}  // namespace sr2fix
