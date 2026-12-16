#pragma once

namespace sr2fix {
namespace mem_diag {

// Marco 5: diagnostico. So observa, nao muda nada no jogo.
// - A cada reportSeconds: memoria do processo, espaco de enderecamento de 32 bits (maior bloco livre),
//   handles e as threads que mais usam CPU (com o endereco de inicio de cada uma).
// - A cada quadro (hook de Present): detecta travadas (>= spikeMs e >= 3x a mediana recente) e registra
//   o que aconteceu naquele quadro: leituras de disco (ReadFile do jogo), tempo nelas e em qual thread.
void Configure(bool enabled, int reportSeconds, int spikeMs);
bool Enabled();
// Fase 1: hooks de IAT de leitura de arquivo (exe e DFEngine).
void InstallHooks();
// Fase 2: thread de relatorio.
void Start();
// Hook de Present, depois do limitador (mede o quadro como o jogo o entrega).
void OnPresent();
// DLL_PROCESS_DETACH: resumo da sessao.
void LogTotals();

}  // namespace mem_diag
}  // namespace sr2fix
