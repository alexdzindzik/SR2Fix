#pragma once
// Logica pura do diagnostico de memoria e travadas (Marco 5). Testada em unit_tests.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sr2fix {
namespace diag {

// Resumo do espaco de enderecamento de 32 bits (sem LAA o teto e 2 GB).
struct VaSummary {
    uint64_t committed = 0, reserved = 0, free = 0, largestFree = 0;
    uint32_t freeBlocks = 0;
    void Add(uint32_t state, uint64_t size) {
        if (state == 0x1000) committed += size;        // MEM_COMMIT
        else if (state == 0x2000) reserved += size;    // MEM_RESERVE
        else if (state == 0x10000) {                   // MEM_FREE
            free += size;
            ++freeBlocks;
            largestFree = std::max(largestFree, size);
        }
    }
    uint64_t Used() const { return committed + reserved; }
};

// Nivel de alerta da memoria: 0 ok, 1 atencao, 2 critico. Um processo de 32 bits costuma falhar alocacoes
// grandes (texturas, streaming) quando o maior bloco livre fica pequeno, mesmo com "memoria sobrando".
inline int VaAlert(const VaSummary& s) {
    const uint64_t mb = 1024 * 1024;
    if (s.largestFree < 32 * mb || s.free < 148 * mb) return 2;  // livre total: vale com 2 ou 4 GB
    if (s.largestFree < 96 * mb || s.free < 348 * mb) return 1;
    return 0;
}

// Detecta quadros lentos em relacao ao ritmo recente (mediana dos ultimos N quadros).
class SpikeDetector {
public:
    explicit SpikeDetector(size_t window = 120) : ring_(window, 0.0) {}
    // true se o quadro e uma travada: >= minMs e >= factor x mediana. Depois registra o quadro.
    bool Feed(double ms, double minMs, double factor, double* medianOut = nullptr) {
        double med = Median();
        if (medianOut) *medianOut = med;
        bool spike = filled_ >= 30 && ms >= minMs && ms >= factor * med;
        ring_[pos_] = ms;
        pos_ = (pos_ + 1) % ring_.size();
        if (filled_ < ring_.size()) ++filled_;
        return spike;
    }
    double Median() const {
        if (filled_ == 0) return 0;
        std::vector<double> v(ring_.begin(), ring_.begin() + static_cast<std::ptrdiff_t>(filled_));
        std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2), v.end());
        return v[v.size() / 2];
    }

private:
    std::vector<double> ring_;
    size_t pos_ = 0, filled_ = 0;
};

// Uso de CPU de uma thread no intervalo, em % de um nucleo.
inline double CpuPercent(uint64_t deltaKernelUser100ns, double seconds) {
    return seconds > 0 ? deltaKernelUser100ns / (seconds * 1e7) * 100.0 : 0;
}

}  // namespace diag
}  // namespace sr2fix
