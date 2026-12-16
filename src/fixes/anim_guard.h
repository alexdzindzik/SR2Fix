#pragma once

namespace sr2fix {
namespace anim_guard {

// [Stability] AnimNaNGuard: protege a mistura de animacoes contra peso invalido (NaN). Ligado por padrao.
// A funcao que mistura as animacoes de um personagem (FUN_00ce9e10 no exe GOG) passa 3 vezes pela lista de
// animacoes. A 1a passada trata peso NaN como "nao usar" e por isso nao prepara a leitura daquela animacao; a 2a e a
// 3a tratam o mesmo NaN como "usar" e leem o cursor nulo -> crash em 0xCE5199 (visto em 15/12/2026, minidump com o
// peso 0xFFC00000). O patch faz a 2a e a 3a passadas testarem como a 1a e conta os NaN pegos (ver anim_guard.cpp).
// Um 3o ponto (peso por osso, 0xCEA123) tinha o mesmo teste e caiu em 0xCE3FE2 ao entrar no carro (16/12/2026);
// agora tambem testa como a 1a passada. Ele e instalado mesmo se os outros 2 nao forem achados (e vice-versa).
void Configure(bool enabled);
bool Enabled();
// Fase 2 (codigo do exe ja decifrado): acha os 2 pontos por AOB e instala o patch.
void Start();
// Testes: roda o stub do peso por osso com o peso dado (fora do jogo, so com o patch inativo). Devolve 1 = chama a
// leitura dos ossos, 0 = grava peso 0, -1 = nao rodou; anim recebe o numero da animacao guardado quando e NaN.
int SelfTestPerBone(float weight, long* anim);
long PerBoneHits();
// Hook de IDirect3DDevice9::Present: conta quadros e grava no log (no maximo 1 linha a cada 5 s) os NaN pegos.
void OnPresent();

}  // namespace anim_guard
}  // namespace sr2fix
