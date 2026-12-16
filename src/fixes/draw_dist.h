#pragma once

namespace sr2fix {
namespace draw_dist {

// Distancia de desenho: mantem a variavel interna "City Render Fade Dist Scale" (multiplicador da distancia em
// que os objetos da cidade somem / trocam de modelo; o jogo usa 1.0 e volta para 1.0 em alguns momentos)
// no valor do ini. A variavel e achada pelo nome na tabela de debug do jogo (ver debug_vars.h).
// toggleKey: alterna entre 1.0 (original) e fadeScale, para comparar.
// shadowDistance > 0: mantem "City Shadow Dist" (ate onde as sombras aparecem, em metros) nesse valor;
// independe de enabled. 0 = o jogo decide (cerca de 125 m).
void Configure(bool enabled, float fadeScale, int toggleKey, float shadowDistance);
// Fase 2 (codigo do exe ja decifrado): acha a variavel e inicia a thread que mantem o valor.
void Start();
// Ini recarregado: nova distancia das sombras (0 = volta ao padrao do jogo).
void ReloadShadows(float shadowDistance);

}  // namespace draw_dist
}  // namespace sr2fix
