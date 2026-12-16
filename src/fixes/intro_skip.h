#pragma once

namespace sr2fix {
namespace intro_skip {

// Pula os videos de logo da abertura (THQ e Volition). O jogo abre cada video com BinkOpen e, se a abertura
// falhar, segue direto para o proximo passo (codigo do proprio jogo). O desvio no IAT do exe faz BinkOpen
// falhar so para os arquivos de logo; os outros videos (historia, tutoriais) tocam normalmente.
void Configure(bool enabled);
// Fase 2 (exe ja decifrado, antes do primeiro video).
void Start();

}  // namespace intro_skip
}  // namespace sr2fix
