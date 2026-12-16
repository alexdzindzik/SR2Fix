#pragma once
#include <string>

namespace sr2fix {
namespace mem_track {

// [Diagnostics] MemTrack: medidor de memoria por pool. Desligado por padrao; so observa, nao muda nada no jogo.
// - Desvios no inicio de 3 funcoes de pool do exe (achadas por AOB; ver mem_track.cpp) contam, por pool, as
//   reservas (init), allocs e bytes. Aviso no log quando um pool e criado depois da carga inicial.
// - A cada intervalo, sem hooks: VirtualQuery no espaco de 32 bits (reservado, commit, livre, maior bloco
//   livre) e bytes privados do processo. Uma linha no sr2fix.log e linhas no sr2fix_memtrack.csv.
// Com enabled = false nada e instalado e Start() nao cria thread.
void Configure(bool enabled, int intervalSeconds, const std::wstring& dir);
bool Enabled();
// Fase 1 (DllMain, antes do codigo do jogo rodar): instala os desvios.
void InstallHooks();
// Fase 2: thread do relatorio; marca o inicio da janela da carga inicial.
void Start();
// DLL_PROCESS_DETACH.
void LogTotals();
// Quantos desvios do MemTrack estao ativos (para testes e para o log).
int HooksInstalled();

}  // namespace mem_track
}  // namespace sr2fix
