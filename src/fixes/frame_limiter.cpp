#include "fixes/frame_limiter.h"

#include <windows.h>

#include <vector>

#include "core/log.h"
#include "fixes/pacing_math.h"

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002  // Windows 10 1803+ (synchapi.h)
#endif

namespace sr2fix {
namespace frame_limiter {
namespace {

bool g_enabled = false;
int g_fps = 60;
int g_statsSec = 0;

bool g_init = false;
int64_t g_freq = 0;
int64_t g_period = 0;
int64_t g_margin = 0;      // quanto antes do prazo o timer acorda; o resto e spin
int64_t g_deadline = 0;
HANDLE g_timer = nullptr;
bool g_highRes = false;

int64_t g_lastPresent = 0;
int64_t g_windowStart = 0;
double g_waitedMs = 0;     // tempo segurado pelo limitador na janela de estatistica
std::vector<double> g_samples;

// O QueryPerformanceCounter chamado daqui e o do kernel32 (os hooks de tempo so trocam a IAT do jogo),
// entao o limitador usa o relogio real mesmo com [Timing] Enabled=1.
int64_t Now() {
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return c.QuadPart;
}

void Init() {
    g_init = true;
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    g_freq = f.QuadPart;
    g_period = pacing::PeriodTicks(g_freq, g_fps);
    g_timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    g_highRes = g_timer != nullptr;
    if (!g_timer) g_timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    // Timer de alta resolucao acorda com ~0,5 ms de folga; o comum depende do tick do sistema (ate 15,6 ms).
    g_margin = g_freq * (g_highRes ? 1000 : 2000) / 1000000;
    if (g_enabled)
        LOG_I("[FrameLimit] Limitador ativo: %d fps (%.3f ms por quadro), timer %s, spin final de %.1f ms",
              g_fps, 1000.0 / g_fps, g_highRes ? "de alta resolucao" : "comum (Windows antigo)",
              g_margin * 1000.0 / g_freq);
    if (g_statsSec > 0) {
        LOG_I("[FrameLimit] Estatistica de frame time a cada %d s", g_statsSec);
        g_samples.reserve(static_cast<size_t>(g_statsSec) * 300);
    }
}

void WaitUntil(int64_t deadline) {
    for (;;) {
        int64_t rem = deadline - Now();
        if (rem <= 0) return;
        int64_t sleep = pacing::SleepTicks(rem, g_margin);
        if (sleep > 0 && g_timer) {
            LARGE_INTEGER due;
            due.QuadPart = -pacing::TicksTo100ns(sleep, g_freq);  // negativo = relativo
            if (SetWaitableTimer(g_timer, &due, 0, nullptr, nullptr, FALSE))
                WaitForSingleObject(g_timer, INFINITE);
            else
                Sleep(0);
            continue;  // recalcula: o timer pode acordar cedo ou tarde
        }
        while (Now() < deadline) YieldProcessor();
        return;
    }
}

void Report(int64_t now) {
    pacing::FrameStats s = pacing::Compute(g_samples);
    double seconds = static_cast<double>(now - g_windowStart) / g_freq;
    LOG_I("[FrameLimit] %.0f s: %d quadros, %.1f fps; frame time medio %.2f ms, mediana %.2f, p99 %.2f "
          "(1%% low %.1f fps), min %.2f, max %.2f, desvio %.2f ms; %d picos >2x mediana; limitador segurou %.0f ms",
          seconds, s.count, s.fps, s.avgMs, s.p50Ms, s.p99Ms, s.low1Fps, s.minMs, s.maxMs, s.stdevMs, s.spikes,
          g_waitedMs);
    g_samples.clear();
    g_waitedMs = 0;
    g_windowStart = now;
}

}  // namespace

void Configure(bool enabled, int fps, int statsSeconds) {
    g_enabled = enabled;
    g_fps = fps > 0 ? fps : 60;
    g_statsSec = statsSeconds;
}

bool Active() { return g_enabled || g_statsSec > 0; }

bool LimitEnabled() { return g_enabled; }

bool Reload(bool enabled, int fps) {
    if (!g_enabled) return !enabled;  // ligar com o jogo aberto: so reiniciando
    if (!enabled) fps = 1000;         // "desligar" = sem limite pratico
    if (fps <= 0) fps = 60;
    if (fps == g_fps) return true;
    g_fps = fps;
    if (g_init) g_period = pacing::PeriodTicks(g_freq, g_fps);
    LOG_I("[FrameLimit] Novo limite pelo ini: %d fps", fps);
    return true;
}

void BeforePresent() {
    if (!Active()) return;
    if (!g_init) Init();
    if (g_enabled) {
        int64_t start = Now();
        g_deadline = pacing::NextDeadline(g_deadline, start, g_period);
        WaitUntil(g_deadline);
        if (g_statsSec > 0) g_waitedMs += static_cast<double>(Now() - start) * 1000.0 / g_freq;
    }
    if (g_statsSec > 0) {
        int64_t now = Now();
        if (g_lastPresent) g_samples.push_back(static_cast<double>(now - g_lastPresent) * 1000.0 / g_freq);
        g_lastPresent = now;
        if (!g_windowStart) g_windowStart = now;
        if (now - g_windowStart >= static_cast<int64_t>(g_statsSec) * g_freq) Report(now);
    }
}

}  // namespace frame_limiter
}  // namespace sr2fix
