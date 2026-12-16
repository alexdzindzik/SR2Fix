#pragma once
// Matematica pura do limitador de FPS (Marco 4). Sem Windows: testada em unit_tests.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sr2fix {
namespace pacing {

// Ticks de relogio por quadro (arredondado).
inline int64_t PeriodTicks(int64_t freq, int fps) { return fps > 0 ? (freq + fps / 2) / fps : 0; }

// Prazo do proximo quadro. Avanca um periodo a partir do prazo anterior (o ritmo nao deriva).
// Se o quadro atrasou mais de um periodo inteiro (carregamento, Alt+Tab), recomeca do agora,
// em vez de soltar uma rajada de quadros para "recuperar" o tempo perdido.
inline int64_t NextDeadline(int64_t prev, int64_t now, int64_t period) {
    if (prev == 0) return now;
    int64_t next = prev + period;
    if (now - next > period) return now;
    return next;
}

// Quanto dormir no timer antes de terminar a espera girando (spin). margin = precisao do timer.
inline int64_t SleepTicks(int64_t remaining, int64_t margin) { return remaining > margin ? remaining - margin : 0; }

// Ticks do relogio para unidades de 100 ns (SetWaitableTimer), sem estourar 64 bits.
inline int64_t TicksTo100ns(int64_t ticks, int64_t freq) {
    return (ticks / freq) * 10000000 + (ticks % freq) * 10000000 / freq;
}

struct FrameStats {
    int count = 0;
    double avgMs = 0, minMs = 0, p50Ms = 0, p99Ms = 0, maxMs = 0, stdevMs = 0;
    double fps = 0;        // quadros / tempo total
    double low1Fps = 0;    // "1% low": 1000 / p99
    int spikes = 0;        // quadros acima de 2x a mediana (travadinhas visiveis)
};

inline double Percentile(std::vector<double> sorted, double p) {
    if (sorted.empty()) return 0;
    size_t idx = static_cast<size_t>(std::ceil(p * sorted.size())) ;
    if (idx > 0) --idx;
    return sorted[std::min(idx, sorted.size() - 1)];
}

inline FrameStats Compute(const std::vector<double>& ms) {
    FrameStats s;
    if (ms.empty()) return s;
    std::vector<double> v(ms);
    std::sort(v.begin(), v.end());
    double sum = 0;
    for (double x : v) sum += x;
    s.count = static_cast<int>(v.size());
    s.avgMs = sum / v.size();
    double var = 0;
    for (double x : v) var += (x - s.avgMs) * (x - s.avgMs);
    s.stdevMs = std::sqrt(var / v.size());
    s.minMs = v.front();
    s.maxMs = v.back();
    s.p50Ms = Percentile(v, 0.50);
    s.p99Ms = Percentile(v, 0.99);
    s.fps = sum > 0 ? 1000.0 * v.size() / sum : 0;
    s.low1Fps = s.p99Ms > 0 ? 1000.0 / s.p99Ms : 0;
    for (double x : v) if (x > 2.0 * s.p50Ms) ++s.spikes;
    return s;
}

}  // namespace pacing
}  // namespace sr2fix
