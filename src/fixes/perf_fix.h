#pragma once

namespace sr2fix {
namespace perf_fix {

struct Settings {
    bool removeGameSleep = true;  // [Performance] RemoveGameSleep
    bool backgroundFullSpeed = true;  // [Performance] BackgroundFullSpeed
    bool fastSync = true;             // [Performance] FastSync
    bool fastWorkers = true;          // [Performance] FastWorkers
};

// Troca chamadas de Sleep do proprio jogo (achadas por AOB, nada fixo) por funcoes nossas:
// - depois de cada Present: acima de 35 FPS o jogo dorme (1/35 s - tempo do quadro) / 2. Com RemoveGameSleep=1
//   nao dorme; o ritmo fica com o [FrameLimit].
// - sem foco (Alt+Tab, outro monitor): o laco do jogo dorme 50 ms por volta, o que derruba o jogo para ~17 FPS.
//   Com BackgroundFullSpeed=1 nao dorme; o jogo segue no ritmo do [FrameLimit].
void Configure(const Settings& s);
void Start();                       // fase 2 (exe ja decifrado)
bool Reload(const Settings& s);     // ao vivo

}  // namespace perf_fix
}  // namespace sr2fix
