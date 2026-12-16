#pragma once
// Hora do jogo (0..23) e minuto, lidos dos bytes que a funcao Lua set_time_of_day usa (assinatura em night_math.h).
// Procurada na primeira chamada (no exe da Steam o codigo so fica legivel com o jogo aberto). So leitura.
namespace sr2fix {
namespace game_clock {

// false se o relogio nao foi achado (o log diz por que, uma vez).
bool Now(int* hour, int* minute);

}  // namespace game_clock
}  // namespace sr2fix
