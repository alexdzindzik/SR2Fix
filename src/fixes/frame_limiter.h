#pragma once

namespace sr2fix {
namespace frame_limiter {

// Marco 4. enabled: segura cada quadro ate o prazo (1/fps) antes do Present.
// statsSeconds > 0: grava no log a estatistica de frame time a cada N segundos (funciona com o limitador desligado).
void Configure(bool enabled, int fps, int statsSeconds);
bool Active();
// true se o limite foi ligado ao abrir o jogo (so assim muda ao vivo).
bool LimitEnabled();
// Ini recarregado com o jogo aberto: novo limite de FPS (so se o limitador ja estava ligado). false = reiniciar.
bool Reload(bool enabled, int fps);
// Chamado pelo hook de IDirect3DDevice9::Present, antes de repassar ao D3D.
void BeforePresent();

}  // namespace frame_limiter
}  // namespace sr2fix
