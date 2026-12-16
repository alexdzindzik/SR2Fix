#pragma once

namespace sr2fix {
namespace io_fix {

// Correcao do vazamento de eventos: quando o jogo fecha um arquivo aberto no modo assincrono, fecha tambem
// o evento que ele criou para esse arquivo (o jogo nao fecha e acumula milhares de handles).
// Hooks de IAT (CreateFileA, CreateEventW, CloseHandle) no exe; instalar DEPOIS dos hooks de diagnostico,
// para ver o endereco de retorno do proprio jogo.
// cachedPackages: tira FILE_FLAG_NO_BUFFERING quando o jogo abre um .vpp_pc ([Preload] CachedPackages).
void Configure(bool closeFileEvents, bool cachedPackages);
void InstallHooks();
void LogTotals();

}  // namespace io_fix
}  // namespace sr2fix
