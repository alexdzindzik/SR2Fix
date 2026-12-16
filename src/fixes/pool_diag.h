#pragma once

namespace sr2fix {
namespace pool_diag {

// Memoria e LOD, passo 1: mede os pools de memoria do jogo. So le, nao muda nada.
// Acha as classes de pool pela RTTI do exe, lista os objetos de pool na imagem do exe e, a cada meio segundo,
// le uso e tamanho de cada um. Registra o pico, avisa quando um pool passa de 98% pela primeira vez e, a cada
// reportSeconds, lista os mais cheios.
void Configure(bool enabled, int reportSeconds);
// Fase 2.
void Start();
// DLL_PROCESS_DETACH: resumo com o pico de cada pool.
void LogTotals();

}  // namespace pool_diag
}  // namespace sr2fix
