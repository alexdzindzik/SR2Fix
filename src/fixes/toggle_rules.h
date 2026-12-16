// Regra das opcoes que tem tecla e chave no ini (F5, F6, F7, F10).
#pragma once

namespace sr2fix {
namespace toggle_rules {

// Estado depois de reler o ini. O painel regrava o ini a cada ajuste, entao a releitura so pode mexer no que a
// tecla escolheu quando a propria chave mudou; qualquer outra mudanca no arquivo mantem o estado atual.
inline bool AfterReload(bool now, bool iniBefore, bool iniNow) { return iniBefore == iniNow ? now : iniNow; }

}  // namespace toggle_rules
}  // namespace sr2fix
