#pragma once

namespace sr2fix {
namespace prompt_fix {

// Botoes do controle nos prompts ("Pressione [E] para..."): com o controle em uso, troca a imagem da tecla
// pelo icone do Xbox 360 do botao ligado ao mesmo comando. mode: 0 automatico (o ultimo usado: controle ou
// teclado/mouse), 1 sempre controle, 2 desligado.
// buttons: trocas manuais "comando:botao" (ex.: "14:B"), para comandos em que a tabela do jogo nao bate com o
// botao que de fato faz a acao no controle.
void Configure(bool enabled, int mode, const char* buttons);
// Fase 2 (codigo do exe ja decifrado): acha a funcao por padrao de bytes e instala o desvio.
void Start();
// Ini recarregado: modo e trocas manuais. false = precisa reiniciar (estava desligado).
bool Reload(bool enabled, int mode, const char* buttons);

}  // namespace prompt_fix
}  // namespace sr2fix
