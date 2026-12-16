#pragma once
// Marco 2: correcao do relogio.
// O jogo divide QueryPerformanceFrequency por 1.000 e por 1.000.000 com divisao INTEIRA
// (__aulldiv em 0xCB2370, chamado pela funcao de calibracao que grava 0x23464F8 e 0x2346500;
// confirmado no disassembly do .text decifrado). Se a frequencia nao for multipla de 1.000.000,
// os "ticks por microssegundo" ficam truncados e o jogo acelera (ex.: 3.579.545 Hz -> 3 -> +19%).
// A correcao entrega ao jogo uma frequencia fixa de 10 MHz e converte o contador na mesma escala.
#include <cstdint>

namespace sr2fix {
namespace qpc_math {

const int64_t kTargetFreq = 10000000;  // 10 MHz: multipla de 1.000 e de 1.000.000

inline bool NeedsNormalization(int64_t realFreq) { return realFreq > 0 && realFreq % 1000000 != 0; }

// Converte um valor do contador real (relativo a `base`) para a escala de 10 MHz, sem estouro.
inline int64_t Scale(int64_t counter, int64_t base, int64_t realFreq) {
    int64_t delta = counter - base;
    if (delta < 0) delta = 0;  // o contador do Windows e monotono; protege contra uso fora de ordem
    int64_t q = delta / realFreq, r = delta % realFreq;
    return q * kTargetFreq + (r * kTargetFreq) / realFreq;
}

// Quanto o jogo acelera com a frequencia real (1.0 = nada). Usado so no log.
inline double SpeedError(int64_t realFreq) {
    int64_t perUs = realFreq / 1000000;
    return perUs > 0 ? double(realFreq) / double(perUs * 1000000) : 0.0;
}

}  // namespace qpc_math
}  // namespace sr2fix
