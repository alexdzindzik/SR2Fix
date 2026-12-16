#include "fixes/sim_stats.h"

#include <windows.h>

#include <cstdint>
#include <vector>

#include "core/log.h"
#include "core/patch.h"
#include "fixes/mem_track_rules.h"
#include "fixes/pacing_math.h"
#include "fixes/sim_stats_math.h"

// Enderecos (exe GOG; o da Steam e a mesma compilacao depois de decifrado). Detalhes em
// research/plano-fisica-60-render-livre.md. Todos lidos de instrucoes achadas por AOB, nunca fixos:
//  relogio  FUN_00bf0710 (0xBF0710): "add [contador],ebx" no inicio -> contador de quadros 0x0252A3C4
//  tempos   0xBF07E7 dentro do relogio: "fstp [real]; movss xmm0,[real]; fld [max]; movss [jogo],xmm0"
//           -> dt real 0x00E84380 e dt do jogo 0x00E8437C
//  havok    FUN_006fa0e0 (0x6FA11E): "fldz; fstp [fisQuadro]; xor ebx,ebx; fld [dtJogo]; xor ebp,ebp; fadd [acum]"
//           -> tempo de fisica do quadro 0x02527DCC e acumulador 0x02527DC8
//  quantum  FUN_0051d800 (0x51D8A4): "fld [1/60]; fstp [quantum]" -> 0x02527DA4
//  estado   FUN_00520450 (0x520540): "call; call; cmp [noJogo],0; je; cmp [pausa],0" -> 0x025272DE e 0x025273B4

namespace sr2fix {
namespace sim_stats {
namespace {

bool g_enabled = false;
int g_intervalSec = 30;
bool g_ready = false;

const volatile uint32_t* g_counter = nullptr;
const volatile float* g_realDt = nullptr;
const volatile float* g_gameDt = nullptr;
const volatile float* g_physTime = nullptr;
const volatile float* g_acc = nullptr;
const volatile float* g_quantum = nullptr;
const volatile uint8_t* g_inGame = nullptr;
const volatile uint8_t* g_paused = nullptr;

int64_t g_freq = 0;
int64_t g_windowStart = 0;
int64_t g_lastPresent = 0;
int64_t g_lastAdvance = 0;
uint32_t g_lastCounter = 0;
bool g_haveCounter = false;

sim_stats_math::Window g_w;
std::vector<double> g_realMs;     // dt real do jogo (com o Sleep do proprio jogo), ms
std::vector<double> g_presentMs;  // intervalo entre Presents no jogo, ms
std::vector<double> g_advanceMs;  // intervalo medido entre Presents com quadro novo do jogo, ms
float g_quantumSeen = 0;
int g_state[4] = {};  // Presents por (flag 0x025272DE, flag 0x025273B4): 00, 01, 10, 11

int64_t Now() {
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return c.QuadPart;
}

uintptr_t Find(const char* name, const char* aob) {
    uint8_t pat[64];
    char mask[65];
    size_t n = mem_track_rules::ParseAob(aob, pat, mask, sizeof(pat));
    int hits = 0;
    uintptr_t at = n ? patch::FindUnique("SimStats", name, pat, mask, n, &hits) : 0;
    if (!at) LOG_W("[SimStats] %s: assinatura encontrada %d vezes (esperado 1)", name, hits);
    return at;
}

template <typename T>
const volatile T* PtrAt(uintptr_t insn, size_t off) {
    return reinterpret_cast<const volatile T*>(*reinterpret_cast<const uint32_t*>(insn + off));
}

void Report(int64_t now) {
    using sim_stats_math::Pct;
    const sim_stats_math::Window& w = g_w;
    double sec = static_cast<double>(now - g_windowStart) / g_freq;
    LOG_I("[SimStats] %.0f s: flags do relogio (de,b4) por Present: 0/0=%d 0/1=%d 1/0=%d 1/1=%d", sec, g_state[0],
          g_state[1], g_state[2], g_state[3]);
    if (w.presents == 0) return;
    pacing::FrameStats real = pacing::Compute(g_realMs);
    pacing::FrameStats pres = pacing::Compute(g_presentMs);
    pacing::FrameStats adv = pacing::Compute(g_advanceMs);
    int s = w.sampled;
    LOG_I("[SimStats] %.0f s: %d Presents (%.1f/s), %d quadros do jogo (%.1f/s); Present sem quadro novo %d, "
          "quadros sem Present %d; quantum %.5f s (%.2f Hz)",
          sec, w.presents, w.presents / sec, w.gameFrames, w.gameFrames / sec, w.presentsNoNewFrame, w.framesUnseen,
          g_quantumSeen, g_quantumSeen > 0 ? 1.0 / g_quantumSeen : 0.0);
    LOG_I("[SimStats]   dt do jogo em quanta: 0=%.1f%% 1=%.1f%% 2=%.1f%% 3=%.1f%% 4+=%.1f%%; multiplo exato %.1f%%; "
          "passos do Havok por quadro: 0=%.1f%% 1=%.1f%% 2=%.1f%% 3=%.1f%% 4+=%.1f%%; acumulador medio %.3f quanta",
          Pct(w.dtBin[0], s), Pct(w.dtBin[1], s), Pct(w.dtBin[2], s), Pct(w.dtBin[3], s), Pct(w.dtBin[4], s),
          Pct(w.exact, s), Pct(w.stepBin[0], s), Pct(w.stepBin[1], s), Pct(w.stepBin[2], s), Pct(w.stepBin[3], s),
          Pct(w.stepBin[4], s), s > 0 ? w.accSum / s : 0.0);
    LOG_I("[SimStats]   dt real do jogo (ms): medio %.2f, mediana %.2f, p99 %.2f, min %.2f, max %.2f | "
          "entre Presents: medio %.2f, mediana %.2f, p99 %.2f | entre quadros novos: medio %.2f, mediana %.2f, p99 %.2f",
          real.avgMs, real.p50Ms, real.p99Ms, real.minMs, real.maxMs, pres.avgMs, pres.p50Ms, pres.p99Ms, adv.avgMs,
          adv.p50Ms, adv.p99Ms);
}

}  // namespace

void Configure(bool enabled, int intervalSeconds) {
    g_enabled = enabled;
    g_intervalSec = intervalSeconds > 0 ? intervalSeconds : 30;
}

bool Enabled() { return g_enabled; }

void Start() {
    if (!g_enabled || g_ready) return;
    uintptr_t clock = Find("relogio do quadro", "55 8B EC 83 E4 F8 83 EC 0C 53 BB 01 00 00 00 01 1D ?? ?? ?? ?? 80 3D "
                                                "?? ?? ?? ?? 00 56 57 8B F0");
    uintptr_t times = Find("tempos do quadro", "D9 1D ?? ?? ?? ?? F3 0F 10 05 ?? ?? ?? ?? D9 05 ?? ?? ?? ?? F3 0F 11 05");
    uintptr_t havok = Find("passo do Havok", "D9 EE D9 1D ?? ?? ?? ?? 33 DB D9 05 ?? ?? ?? ?? 33 ED D8 05 ?? ?? ?? ?? D9 1D");
    uintptr_t quant = Find("quantum", "D9 05 ?? ?? ?? ?? D9 1D ?? ?? ?? ?? A2 ?? ?? ?? ?? BA 80 02 00 00");
    uintptr_t state = Find("estado do jogo", "E8 ?? ?? ?? ?? E8 ?? ?? ?? ?? 80 3D ?? ?? ?? ?? 00 74 5C 80 3D ?? ?? ?? ?? "
                                             "00 75 53 33 C0 83 EC 08 38 05");
    if (!clock || !times || !havok || !quant || !state) {
        LOG_W("[SimStats] Enderecos incompletos; medicao desligada");
        return;
    }
    g_counter = PtrAt<uint32_t>(clock, 0x11);
    g_realDt = PtrAt<float>(times, 0x02);
    g_gameDt = PtrAt<float>(times, 0x18);
    g_physTime = PtrAt<float>(havok, 0x04);
    g_acc = PtrAt<float>(havok, 0x14);
    g_quantum = PtrAt<float>(quant, 0x08);
    g_inGame = PtrAt<uint8_t>(state, 0x0C);
    g_paused = PtrAt<uint8_t>(state, 0x15);
    const volatile float* gameDt2 = PtrAt<float>(havok, 0x0C);
    if (gameDt2 != g_gameDt) {
        LOG_W("[SimStats] dt do jogo diferente nas duas assinaturas (0x%08X x 0x%08X); medicao desligada",
              static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_gameDt)),
              static_cast<uint32_t>(reinterpret_cast<uintptr_t>(gameDt2)));
        return;
    }
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    g_freq = f.QuadPart;
    g_realMs.reserve(static_cast<size_t>(g_intervalSec) * 300);
    g_presentMs.reserve(static_cast<size_t>(g_intervalSec) * 300);
    g_advanceMs.reserve(static_cast<size_t>(g_intervalSec) * 300);
    g_ready = true;
    auto a = [](const volatile void* p) { return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p)); };
    LOG_I("[SimStats] Medindo a cada %d s (so leitura). contador 0x%08X, dt real 0x%08X, dt jogo 0x%08X, "
          "fisica do quadro 0x%08X, acumulador 0x%08X, quantum 0x%08X, no jogo 0x%08X, pausa 0x%08X",
          g_intervalSec, a(g_counter), a(g_realDt), a(g_gameDt), a(g_physTime), a(g_acc), a(g_quantum), a(g_inGame),
          a(g_paused));
}

void OnPresent() {
    if (!g_ready) return;
    int64_t now = Now();
    if (!g_windowStart) g_windowStart = now;
    uint32_t counter = *g_counter;
    uint32_t advanced = g_haveCounter ? sim_stats_math::Advanced(g_lastCounter, counter) : 0;
    g_lastCounter = counter;
    bool first = !g_haveCounter;
    g_haveCounter = true;

    // As duas flags que o quadro do jogo testa antes de chamar o relogio (0x520540): a combinacao "1/0" faz o
    // relogio arredondar o quadro para multiplos do quantum. Contadas aqui para ver qual vale no jogo de verdade.
    int st = (*g_inGame != 0 ? 2 : 0) + (*g_paused != 0 ? 1 : 0);
    ++g_state[st];
    if (first) {
        ++g_w.presentsOutside;
    } else {
        float q = *g_quantum;
        g_quantumSeen = q;
        g_w.AddPresent(advanced, *g_gameDt, q, *g_physTime, *g_acc);
        if (g_lastPresent) g_presentMs.push_back(static_cast<double>(now - g_lastPresent) * 1000.0 / g_freq);
        g_lastPresent = now;
        if (advanced > 0) {
            g_realMs.push_back(static_cast<double>(*g_realDt) * 1000.0);
            if (g_lastAdvance) g_advanceMs.push_back(static_cast<double>(now - g_lastAdvance) * 1000.0 / g_freq);
            g_lastAdvance = now;
        }
    }
    if (now - g_windowStart >= static_cast<int64_t>(g_intervalSec) * g_freq) {
        Report(now);
        g_w.Reset();
        g_realMs.clear();
        g_presentMs.clear();
        g_advanceMs.clear();
        for (int& c : g_state) c = 0;
        g_windowStart = now;
    }
}

}  // namespace sim_stats
}  // namespace sr2fix
