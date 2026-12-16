#pragma once
#include <cstdint>

namespace sr2fix {
namespace kbm_watch {

// Uso real de teclado e mouse, visto pelo proprio DirectInput do jogo (somos o dinput8.dll).
// GetLastInputInfo nao serve: no PC do Night ele avanca sozinho com o jogo aberto, mesmo so com o controle,
// e os prompts voltavam para o teclado a cada 1-2 s.
// Chamado pelo proxy logo depois do DirectInput8Create real: desvia CreateDevice e, nos dispositivos de
// teclado e mouse, GetDeviceState/GetDeviceData (so le o que o jogo recebeu, nao muda nada).
void OnDirectInput(void* di);
// true depois que o jogo criou teclado ou mouse pelo DirectInput.
bool Seen();
// GetTickCount da ultima tecla apertada, botao do mouse ou movimento do mouse; 0 se nunca.
uint32_t LastActivity();

}  // namespace kbm_watch
}  // namespace sr2fix
