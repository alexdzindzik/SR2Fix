#pragma once

#include <string>

namespace sr2fix {
namespace preload {

// Pre-carrega os pacotes de dados do jogo (*.vpp_pc) no cache de arquivos do Windows ao abrir o jogo, numa thread
// nossa com prioridade de disco baixa. Le cada arquivo inteiro uma vez, em blocos de 1 MB num unico buffer: nao usa
// a memoria (2 GB) do jogo. Depois disso as leituras do jogo (pedacos da cidade de 11-14 MB) vem da RAM.
// So roda se sobrar RAM livre (mais que o dobro do total a ler + MinFreeGB). Nada e gravado em disco.
void Configure(bool enabled, const std::wstring& gameDir, int minFreeGb);
void Start();  // fase 1: comeca cedo, em segundo plano

}  // namespace preload
}  // namespace sr2fix
