#pragma once
#include <windows.h>

namespace sr2fix {
namespace timing_probe {

// Marco 2: hooks de tempo. Com fixClock=false so observam; com true normalizam QPF/QPC (ver qpc_math.h).
// Fase 1 (DllMain): troca a IAT do exe e do DFEngine para contar chamadas por chamador.
void InstallHooks(bool fixClock);
// Fase 2: varre o .text decifrado procurando rdtsc/cpuid e inicia a thread de relatorio.
void StartReporting(int intervalSec);
// Chamado pelo hook de Present a cada quadro.
void OnFramePresented();
// Resumo final (DLL_PROCESS_DETACH).
void LogTotals();

}  // namespace timing_probe
}  // namespace sr2fix
