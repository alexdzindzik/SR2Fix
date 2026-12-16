#include "fixes/game_clock.h"

#include <windows.h>

#include <cstdint>
#include <cstring>

#include "core/log.h"
#include "core/patch.h"
#include "fixes/night_math.h"

namespace sr2fix {
namespace game_clock {
namespace {

const volatile uint8_t* g_clock = nullptr;  // hora; o minuto e o byte seguinte
volatile bool g_tried = false;
SRWLOCK g_lock = SRWLOCK_INIT;

// Relogio do jogo pela assinatura de night_math.h (codigo da funcao Lua set_time_of_day). Procurado no primeiro
// quadro (no exe da Steam o codigo so fica legivel depois de aberto). Sem ele a gradacao da noite fica desligada e o painel nao mostra a hora.
void Find() {
    g_tried = true;
    int hits = 0;
    uintptr_t at = patch::FindUnique("Relogio", "relogio do jogo", night::kClockPattern, night::kClockMask,
                                     sizeof(night::kClockPattern), &hits);
    if (!at) {
        LOG_W("[Relogio] Relogio do jogo nao encontrado (%d ocorrencias); sem hora do jogo (gradacao da noite e painel)", hits);
        return;
    }
    uint32_t hour = 0;
    int h2 = 0;
    if (night::FindClock(reinterpret_cast<const uint8_t*>(at), sizeof(night::kClockPattern), &h2) == 0) {
        LOG_W("[Relogio] Codigo do relogio em 0x%08X nao tem hora e minuto vizinhos; sem hora do jogo (gradacao da noite e painel)",
              static_cast<unsigned>(at));
        return;
    }
    memcpy(&hour, reinterpret_cast<const uint8_t*>(at) + 3, 4);
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(reinterpret_cast<void*>(static_cast<uintptr_t>(hour)), &mbi, sizeof(mbi)) ||
        mbi.State != MEM_COMMIT || !(mbi.Protect & (PAGE_READWRITE | PAGE_READONLY | PAGE_WRITECOPY))) {
        LOG_W("[Relogio] Endereco da hora 0x%08X nao e legivel; sem hora do jogo (gradacao da noite e painel)", hour);
        return;
    }
    g_clock = reinterpret_cast<const volatile uint8_t*>(static_cast<uintptr_t>(hour));
    LOG_I("[Relogio] Relogio do jogo: hora em 0x%08X (codigo em 0x%08X); agora %02u:%02u", hour,
          static_cast<unsigned>(at), g_clock[0], g_clock[1]);
}

}  // namespace

bool Now(int* hour, int* minute) {
    if (!g_tried) {
        AcquireSRWLockExclusive(&g_lock);
        if (!g_tried) Find();
        ReleaseSRWLockExclusive(&g_lock);
    }
    if (!g_clock) return false;
    int h = g_clock[0], m = g_clock[1];
    if (h > 23 || m > 59) return false;
    if (hour) *hour = h;
    if (minute) *minute = m;
    return true;
}

}  // namespace game_clock
}  // namespace sr2fix
