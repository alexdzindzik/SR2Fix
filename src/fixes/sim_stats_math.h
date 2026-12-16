// Contas do [Diagnostics] SimStats, separadas para teste unitario (sem Windows, sem memoria do jogo).
#pragma once

#include <cmath>
#include <cstdint>

namespace sr2fix {
namespace sim_stats_math {

constexpr int kBins = 5;  // 0, 1, 2, 3, 4 ou mais

// Quantos "quanta" (1/60 s no jogo original) cabem em dt, arredondado; limitado a kBins-1.
inline int QuantaBin(float dt, float quantum) {
    if (!(quantum > 0.0f) || !(dt >= 0.0f)) return 0;
    long k = std::lround(static_cast<double>(dt) / quantum);
    if (k < 0) k = 0;
    if (k > kBins - 1) k = kBins - 1;
    return static_cast<int>(k);
}

// dt e multiplo inteiro (>= 1) do quantum, com folga de 0,1% do quantum (erro de float).
inline bool IsExactMultiple(float dt, float quantum) {
    if (!(quantum > 0.0f) || !(dt > 0.0f)) return false;
    double k = std::floor(static_cast<double>(dt) / quantum + 0.5);
    if (k < 1) return false;
    return std::fabs(dt - k * quantum) <= quantum * 0.001;
}

// Quadros do jogo que passaram entre duas leituras do contador (que da a volta em 2^32).
inline uint32_t Advanced(uint32_t prev, uint32_t now) { return now - prev; }

struct Window {
    int presents = 0;            // Present no jogo (nao pausado)
    int presentsNoNewFrame = 0;  // Present sem quadro novo do jogo desde o anterior
    int presentsOutside = 0;     // Present no menu, carregamento ou pausa
    int gameFrames = 0;          // quadros do jogo (soma do contador)
    int framesUnseen = 0;        // quadros do jogo que passaram sem Present no meio
    int dtBin[kBins] = {};       // dt do jogo em multiplos do quantum
    int stepBin[kBins] = {};     // passos do Havok no quadro
    int exact = 0;               // dt do jogo multiplo exato do quantum
    int sampled = 0;             // quadros do jogo amostrados (1 por Present com quadro novo)
    double accSum = 0;           // soma do acumulador do Havok (em quanta) nos amostrados

    void Reset() { *this = Window(); }

    // Um Present dentro do jogo. advanced = quadros do jogo desde o Present anterior.
    void AddPresent(uint32_t advanced, float gameDt, float quantum, float physTime, float acc) {
        ++presents;
        if (advanced == 0) {
            ++presentsNoNewFrame;
            return;
        }
        gameFrames += static_cast<int>(advanced);
        if (advanced > 1) framesUnseen += static_cast<int>(advanced - 1);
        ++sampled;
        ++dtBin[QuantaBin(gameDt, quantum)];
        ++stepBin[QuantaBin(physTime, quantum)];
        if (IsExactMultiple(gameDt, quantum)) ++exact;
        if (quantum > 0.0f) accSum += acc / quantum;
    }
};

inline double Pct(int part, int total) { return total > 0 ? 100.0 * part / total : 0.0; }

}  // namespace sim_stats_math
}  // namespace sr2fix
