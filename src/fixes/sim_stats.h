#pragma once

namespace sr2fix {
namespace sim_stats {

// [Diagnostics] SimStats: mede o laco do jogo e o passo da fisica (Havok). Desligado por padrao.
// So le variaveis do jogo (enderecos achados por AOB na fase 2; ver sim_stats.cpp): nao instala desvio e nao
// grava nada na memoria do jogo. Em cada Present le o contador de quadros do jogo, o dt do jogo, o dt real, o
// quantum (1/60), o tempo de fisica do quadro e o acumulador do Havok. A cada intervalo grava uma linha no log.
void Configure(bool enabled, int intervalSeconds);
bool Enabled();
// Fase 2 (codigo do exe ja decifrado): acha os enderecos.
void Start();
// Hook de IDirect3DDevice9::Present (depois do limitador).
void OnPresent();

}  // namespace sim_stats
}  // namespace sr2fix
