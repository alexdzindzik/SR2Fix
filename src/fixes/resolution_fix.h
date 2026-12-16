#pragma once

namespace sr2fix {
namespace resolution_fix {

// Poe a resolucao nativa do monitor (ou width x height do ini) na lista fixa do menu de video,
// no lugar de 2048x1536. O jogo monta os textos do menu logo no inicio, antes de criar o D3D, entao isto roda
// na fase 1 (DllMain); a tabela fica em dados inicializados, que o SteamStub nao cifra.
// monitor: [Window] Monitor (0 = principal). width/height 0 = resolucao atual do monitor.
// Devolve true se a lista ja tem (ou passou a ter) a resolucao.
bool Apply(int monitor, int width, int height);
// Fase 2: thread de baixa prioridade que troca o texto "2048x1536" do menu pelo da resolucao nova
// assim que o jogo carrega os scripts da interface (procura por alguns minutos e para).
void StartLabelFix();

}  // namespace resolution_fix
}  // namespace sr2fix
