#pragma once

namespace sr2fix {

// Fase 2 da inicializacao: roda uma unica vez, na primeira chamada do jogo a uma funcao
// interceptada (DirectInput8Create ou Direct3DCreate9). Nesse ponto o SteamStub ja
// decifrou o codigo do jogo e nao estamos dentro do loader lock.
void RunPhase2(const char* trigger);

}  // namespace sr2fix
