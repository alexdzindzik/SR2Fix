#include "core/init.h"

#include <windows.h>

#include <cstdio>

#include <vector>

#include <string>

#include "core/config.h"
#include "core/crash.h"
#include "core/patch.h"
#include "core/log.h"
#include "fixes/color_grade.h"
#include "fixes/d3d_probe.h"
#include "fixes/draw_dist.h"
#include "fixes/overlay.h"
#include "fixes/lod_force.h"
#include "fixes/intro_skip.h"
#include "fixes/perf_fix.h"
#include "fixes/preload.h"
#include "fixes/loose_files.h"
#include "fixes/night_math.h"
#include "fixes/shadow_fix.h"
#include "fixes/frame_trace.h"
#include "fixes/font_hd.h"
#include "fixes/ssao.h"
#include "fixes/prompt_fix.h"
#include "fixes/screenshot.h"
#include "fixes/camera_fix.h"
#include "fixes/post_fx.h"
#include "fixes/pad_shortcuts.h"
#include "fixes/pool_diag.h"
#include "fixes/frame_limiter.h"
#include "fixes/io_fix.h"
#include "fixes/mem_diag.h"
#include "fixes/mem_track.h"
#include "fixes/sim_stats.h"
#include "fixes/anim_guard.h"
#include "fixes/resolution_fix.h"
#include "fixes/timing_probe.h"
#include "fixes/window_fix.h"
#include "hooks/iat.h"
#include "util/sysinfo.h"

namespace sr2fix {
namespace {

HMODULE g_self = nullptr;
Config g_cfg;

shadow_fix::SoftSettings SoftShadowSettings(const Config& c) {
    shadow_fix::SoftSettings s;
    s.enabled = c.shadowSoft;
    s.taps = c.shadowSoftTaps;
    s.radius = c.shadowSoftRadius;
    s.bias = c.shadowSoftBias;
    s.noise = c.shadowSoftNoise;
    s.toggleKey = c.shadowSoftToggleKey;
    return s;
}

font_hd::Settings FontSettings(const Config& c) {
    font_hd::Settings s;
    s.enabled = c.hudSharpFonts;
    s.diag = c.hudFontDiag;
    s.scale = c.hudFontScale;
    s.toggleKey = c.hudFontToggleKey;
    return s;
}

overlay::Settings OverlaySettings(const Config& c) {
    overlay::Settings s;
    s.enabled = c.overlayEnabled;
    s.notify = c.overlayNotify;
    s.key = c.overlayKey;
    s.corner = c.overlayCorner;
    s.scale = c.overlayScale;
    s.language = c.overlayLanguage;
    return s;
}

ssao::Settings SsaoSettings(const Config& c) {
    ssao::Settings s;
    s.enabled = c.ssaoEnabled;
    s.strength = c.ssaoStrength;
    s.intensity = c.ssaoIntensity;
    s.radius = c.ssaoRadius;
    s.debug = c.ssaoDebug;
    return s;
}

perf_fix::Settings PerfSettings(const Config& c) {
    perf_fix::Settings s;
    s.removeGameSleep = c.perfRemoveGameSleep;
    s.backgroundFullSpeed = c.perfBackgroundFullSpeed;
    s.fastSync = c.perfFastSync;
    s.fastWorkers = c.perfFastWorkers;
    return s;
}

std::wstring g_dir;
volatile LONG g_phase2 = 0;

typedef void*(WINAPI* Direct3DCreate9Fn)(UINT);
Direct3DCreate9Fn g_realD3DCreate9 = nullptr;
bool g_suefHookedExe = false;
bool g_resolutionDone = false;

// Primeiro ponto em que o codigo do jogo ja esta decifrado e fora do DllMain: dispara a fase 2 antes de criar o D3D.
void* WINAPI HookDirect3DCreate9(UINT sdkVersion) {
    RunPhase2("Direct3DCreate9");
    LOG_I("Direct3DCreate9(SDK %u) chamado pelo jogo", sdkVersion);
    void* d3d = g_realD3DCreate9 ? g_realD3DCreate9(sdkVersion) : nullptr;
    LOG_I("Direct3DCreate9 -> 0x%p", d3d);
    if (g_cfg.timingMeasure || g_cfg.windowEnabled || frame_limiter::Active() || mem_diag::Enabled() || sim_stats::Enabled() || anim_guard::Enabled() ||
        color_grade::Enabled() || overlay::Enabled()) d3d_probe::OnDirect3DCreated(d3d);
    return d3d;
}

// Resumos da sessao, uma vez so, quando o jogo chama ExitProcess. Nesse momento as outras threads ainda vivem e os
// locks funcionam. No DLL_PROCESS_DETACH elas ja foram mortas, talvez segurando o lock do log: registrar la pode travar.
void WINAPI HookExitProcess(UINT code) {
    static volatile LONG s_once = 0;
    if (InterlockedExchange(&s_once, 1) == 0) {
        if (g_cfg.timingMeasure) timing_probe::LogTotals();
        mem_diag::LogTotals();
        pool_diag::LogTotals();
        mem_track::LogTotals();
        io_fix::LogTotals();
        patch::LogSummary();
        LOG_I("Jogo encerrado (codigo %u)", code);
    }
    ExitProcess(code);  // importado pela nossa dll, nao passa pelo hook
}

void InstallPhase1Hooks() {
    HMODULE exe = GetModuleHandleW(nullptr);
    void* orig = nullptr;
    bool ep = HookIat(exe, "KERNEL32.dll", "ExitProcess", reinterpret_cast<void*>(&HookExitProcess), &orig);
    LOG_I("Hook IAT exe!ExitProcess (resumo ao fechar): %s", ep ? "aplicado" : "nao encontrado");
    g_suefHookedExe = HookIat(exe, "KERNEL32.dll", "SetUnhandledExceptionFilter",
                              reinterpret_cast<void*>(&crash::GuardedSetUnhandledExceptionFilter), &orig);
    LOG_I("Hook IAT exe!SetUnhandledExceptionFilter: %s", g_suefHookedExe ? "aplicado" : "nao encontrado");
    HMODULE df = GetModuleHandleW(L"DFEngine.dll");
    if (df) {
        bool ok = HookIat(df, "KERNEL32.dll", "SetUnhandledExceptionFilter",
                          reinterpret_cast<void*>(&crash::GuardedSetUnhandledExceptionFilter), &orig);
        LOG_I("Hook IAT DFEngine!SetUnhandledExceptionFilter: %s", ok ? "aplicado" : "nao encontrado");
    }
    void* realD3D = nullptr;
    bool d3d = HookIat(exe, "d3d9.dll", "Direct3DCreate9", reinterpret_cast<void*>(&HookDirect3DCreate9), &realD3D);
    if (d3d) g_realD3DCreate9 = reinterpret_cast<Direct3DCreate9Fn>(realD3D);
    LOG_I("Hook IAT exe!Direct3DCreate9: %s", d3d ? "aplicado" : "nao encontrado");
}

// [Night] Tables: confere se sr2fix_files\\noite foi gerada com os valores de [Night] que estao no ini.
void CheckNightTables() {
    if (!g_cfg.nightTables) {
        LOG_I("[Noite] Tabelas da noite desligadas (Tables=0)");
        return;
    }
    std::wstring dir = g_dir + L"\\" + std::wstring(g_cfg.filesFolder.begin(), g_cfg.filesFolder.end()) + L"\\noite";
    std::string want = night::Stamp(g_cfg.nightSky, g_cfg.nightBloom, g_cfg.nightGlares, g_cfg.nightShadowDistance);
    FILE* f = nullptr;
    if (_wfopen_s(&f, (dir + L"\\_noite.txt").c_str(), L"rb") != 0 || !f) {
        LOG_W("[Noite] Tables=1, mas %s nao existe: rode tools\\night_files.py <pasta do jogo>", Narrow(dir).c_str());
        return;
    }
    char line[256] = {};
    size_t n = fread(line, 1, sizeof(line) - 1, f);
    fclose(f);
    std::string got(line, n);
    while (!got.empty() && (got.back() == '\n' || got.back() == '\r' || got.back() == ' ')) got.pop_back();
    if (got == want) LOG_I("[Noite] Tabelas da noite ativas: %s", got.c_str());
    else LOG_W("[Noite] Tabelas da noite geradas com %s, mas o ini pede %s: rode tools\\night_files.py de novo "
               "(valendo as geradas)", got.c_str(), want.c_str());
}

void Phase1(HMODULE self) {
    g_self = self;
    g_dir = ModuleDir(self);
    g_cfg = LoadConfig(g_dir + L"\\sr2fix.ini");
    if (g_cfg.logEnabled) log::Open(g_dir + L"\\sr2fix.log", g_cfg.logLevel);
    LOG_I("SR2Fix %s carregado (fase 1, dentro do DllMain), pasta %s", SR2FIX_VERSION, Narrow(g_dir).c_str());
    crash::Install(g_cfg, g_dir + L"\\crashes");
    LOG_I("Crash handler: %s", g_cfg.crashEnabled ? "ativo" : "desligado no ini");
    InstallPhase1Hooks();
    if (g_cfg.timingMeasure || g_cfg.timingEnabled) timing_probe::InstallHooks(g_cfg.timingEnabled);
    d3d_probe::Configure(g_cfg.timingMeasure);
    color_grade::Configure(g_cfg);
    camera_fix::Configure(g_cfg.camera);
    post_fx::Configure(g_cfg.postFx);
    pad_shortcuts::Configure(g_cfg.pad);
    overlay::Configure(OverlaySettings(g_cfg), g_dir + L"\\sr2fix.ini");
    screenshot::Configure(g_dir);
    frame_trace::Configure(g_dir);
    intro_skip::Configure(g_cfg.skipIntro);
    perf_fix::Configure(PerfSettings(g_cfg));
    preload::Configure(g_cfg.preloadEnabled, g_dir, g_cfg.preloadMinFreeGb);
    preload::Start();
    {
        MEMORYSTATUSEX ms = {sizeof(ms)};
        unsigned long long vaMb = GlobalMemoryStatusEx(&ms) ? (ms.ullTotalVirtual >> 20) : 2048;
        int mapSize = AutoShadowMapSize(g_cfg.shadowMapSize, vaMb);
        if (g_cfg.shadowMapSize > 0) LOG_I("[Sombras] Mapa de %d (MapSize do ini)", mapSize);
        else LOG_I("[Sombras] MapSize=Auto: mapa de %d (espaco de 32 bits de %llu MB: %s)", mapSize, vaMb,
                   mapSize == 4096 ? "4 GB, exe com LAA (GOG)" : "2 GB, exe sem LAA (Steam); 4096 nao cabe com folga");
        shadow_fix::Configure(mapSize, g_cfg.shadowPcf, g_cfg.anisotropy);
        shadow_fix::ConfigureSoft(SoftShadowSettings(g_cfg));
    }
    ssao::Configure(SsaoSettings(g_cfg));
    font_hd::Configure(FontSettings(g_cfg), g_dir);
    std::vector<std::wstring> skip;
    if (!g_cfg.drawTables) skip.push_back(L"lod");
    std::vector<std::wstring> prio;
    if (g_cfg.nightTables) prio.push_back(L"noite");
    else skip.push_back(L"noite");
    loose_files::Configure(g_cfg.filesEnabled, g_dir, g_cfg.filesFolder, skip, prio);
    CheckNightTables();
    prompt_fix::Configure(g_cfg.promptsEnabled, g_cfg.promptsMode, g_cfg.promptsButtons.c_str());
    lod_force::Configure(g_cfg.lodMax, g_cfg.lodShaderNight, g_cfg.lodToggleKey);
    draw_dist::Configure(g_cfg.drawEnabled, g_cfg.drawFadeScale, g_cfg.drawToggleKey, g_cfg.shadowDistance);
    window_fix::Configure(g_cfg.windowEnabled, g_cfg.windowMonitor);
    frame_limiter::Configure(g_cfg.frameLimitEnabled, g_cfg.frameLimitFps, g_cfg.frameStatsSec);
    mem_diag::Configure(g_cfg.memDiagEnabled, g_cfg.memDiagReportSec, g_cfg.memDiagSpikeMs);
    pool_diag::Configure(g_cfg.memDiagEnabled && g_cfg.memDiagPools, g_cfg.memDiagPoolReportSec);
    mem_diag::InstallHooks();
    mem_track::Configure(g_cfg.memTrackEnabled, g_cfg.memTrackIntervalSec, g_dir);
    mem_track::InstallHooks();  // MemTrack=0: nao faz nada
    sim_stats::Configure(g_cfg.simStatsEnabled, g_cfg.simStatsIntervalSec);
    anim_guard::Configure(g_cfg.animNaNGuard);
    io_fix::Configure(g_cfg.ioCloseFileEvents, g_cfg.ioCachedPackages);
    io_fix::InstallHooks();  // depois do diagnostico: fica por fora e ve o retorno do jogo
    // Fica no DllMain de proposito: o jogo le a tabela de resolucoes antes de criar o Direct3D (fase 2), e depois disso a
    // troca nao aparece no menu. As consultas de monitor sao do user32, que o exe importa e o Windows ja carregou.
    // Se falhar aqui, a fase 2 tenta de novo.
    if (g_cfg.resolutionEnabled)
        g_resolutionDone = resolution_fix::Apply(g_cfg.windowMonitor, g_cfg.resolutionWidth, g_cfg.resolutionHeight);
}

// ---- Ini recarregado com o jogo aberto ----
// Uma thread olha a data do sr2fix.ini a cada segundo. Quando muda, le de novo e aplica ao vivo o que da
// (cores, camera, atalhos do controle, prompts, sombras, limite de FPS); o resto so vale reiniciando o jogo.
FILETIME IniTime(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA a = {};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) return FILETIME{};
    return a.ftLastWriteTime;
}

void ApplyReload(const Config& n) {
    std::string live, restart;
    auto add = [](std::string& list, const char* name) { list += list.empty() ? name : std::string(", ") + name; };
    if (color_grade::Reload(n)) add(live, "Color"); else add(restart, "Color (ligar)");
    if (camera_fix::Reload(n.camera)) add(live, "Camera"); else add(restart, "Camera (ligar)");
    if (pad_shortcuts::Reload(n.pad)) add(live, "Pad"); else add(restart, "Pad (ligar)");
    if (prompt_fix::Reload(n.promptsEnabled, n.promptsMode, n.promptsButtons.c_str())) add(live, "Prompts");
    else add(restart, "Prompts (ligar)");
    draw_dist::ReloadShadows(n.shadowDistance);
    lod_force::Reload(n.lodMax);
    ssao::Reload(SsaoSettings(n));
    shadow_fix::ReloadSoft(SoftShadowSettings(n));
    font_hd::Reload(FontSettings(n));
    post_fx::Reload(n.postFx);
    add(live, "PostFX, Cutscene");
    overlay::Reload(OverlaySettings(n));
    add(live, "SSAO");
    add(live, "Draw.ShadowDistance");
    if (frame_limiter::Reload(n.frameLimitEnabled, n.frameLimitFps)) add(live, "FrameLimit.Fps");
    else add(restart, "FrameLimit (ligar)");
    if (perf_fix::Reload(PerfSettings(n))) add(live, "Performance");
    else add(restart, "Performance (ligar)");
    // So reiniciando: avisa se mudaram.
    if (n.logLevel != g_cfg.logLevel || n.logEnabled != g_cfg.logEnabled) add(restart, "Log");
    if (n.windowEnabled != g_cfg.windowEnabled || n.windowMonitor != g_cfg.windowMonitor) add(restart, "Window");
    if (n.resolutionEnabled != g_cfg.resolutionEnabled) add(restart, "Resolution");
    if (n.memDiagEnabled != g_cfg.memDiagEnabled || n.memDiagPools != g_cfg.memDiagPools) add(restart, "MemDiag");
    if (n.memTrackEnabled != g_cfg.memTrackEnabled || n.memTrackIntervalSec != g_cfg.memTrackIntervalSec)
        add(restart, "Diagnostics.MemTrack");
    if (n.simStatsEnabled != g_cfg.simStatsEnabled || n.simStatsIntervalSec != g_cfg.simStatsIntervalSec)
        add(restart, "Diagnostics.SimStats");
    if (n.drawEnabled != g_cfg.drawEnabled || n.drawFadeScale != g_cfg.drawFadeScale) add(restart, "Draw.Enabled/FadeScale");
    if (n.crashEnabled != g_cfg.crashEnabled) add(restart, "Crash");
    if (n.overlayEnabled != g_cfg.overlayEnabled) add(restart, "Overlay.Enabled");
    for (const std::string& w : n.warnings) LOG_W("Config: %s", w.c_str());
    LOG_I("[Ini] sr2fix.ini recarregado. Aplicado agora: %s", live.c_str());
    if (!restart.empty()) LOG_I("[Ini] So vale reiniciando o jogo: %s", restart.c_str());
}

DWORD WINAPI IniWatchThread(void*) {
    std::wstring path = g_dir + L"\\sr2fix.ini";
    FILETIME last = IniTime(path);
    for (;;) {
        Sleep(1000);
        FILETIME now = IniTime(path);
        if (CompareFileTime(&now, &last) == 0 || (now.dwLowDateTime == 0 && now.dwHighDateTime == 0)) continue;
        Sleep(300);  // o editor pode ainda estar gravando
        last = IniTime(path);
        Config n = LoadConfig(path);
        if (!n.fileFound) continue;
        ApplyReload(n);
    }
}

}  // namespace

void RunPhase2(const char* trigger) {
    if (InterlockedCompareExchange(&g_phase2, 1, 0) != 0) return;
    LOG_I("Fase 2 iniciada por %s", trigger);
    LOG_I("Config: %s; Log=%s; Crash=%d FullDump=%d MaxDumps=%d; Timing=%d Measure=%d Window=%d FrameLimit=%d(%d fps, stats %ds) MemDiag=%d MemTrack=%d SimStats=%d AnimNaNGuard=%d",
          g_cfg.fileFound ? "sr2fix.ini lido" : "padroes", LogLevelName(g_cfg.logLevel), g_cfg.crashEnabled,
          g_cfg.crashFullDump, g_cfg.crashMaxDumps, g_cfg.timingEnabled, g_cfg.timingMeasure, g_cfg.windowEnabled, g_cfg.frameLimitEnabled,
          g_cfg.frameLimitFps, g_cfg.frameStatsSec, g_cfg.memDiagEnabled, g_cfg.memTrackEnabled, g_cfg.simStatsEnabled,
          g_cfg.animNaNGuard);
    for (const std::string& w : g_cfg.warnings) LOG_W("Config: %s", w.c_str());
    LogEnvironment();
    if (g_suefHookedExe) {
        bool still = IatPointsTo(GetModuleHandleW(nullptr), "KERNEL32.dll", "SetUnhandledExceptionFilter",
                                 reinterpret_cast<void*>(&crash::GuardedSetUnhandledExceptionFilter));
        LOG_I("Hook SetUnhandledExceptionFilter continua no lugar depois do SteamStub: %s", still ? "sim" : "NAO");
    }
    if (g_cfg.resolutionEnabled && !g_resolutionDone) {
        LOG_I("[Resolution] Nova tentativa na fase 2");
        g_resolutionDone = resolution_fix::Apply(g_cfg.windowMonitor, g_cfg.resolutionWidth, g_cfg.resolutionHeight);
    }
    if (g_cfg.resolutionEnabled && g_resolutionDone) resolution_fix::StartLabelFix();
    if (g_cfg.timingMeasure) timing_probe::StartReporting(g_cfg.timingReportSec);
    intro_skip::Start();
    perf_fix::Start();
    loose_files::Start();
    mem_diag::Start();
    pool_diag::Start();
    mem_track::Start();
    sim_stats::Start();  // SimStats=0: nao faz nada
    anim_guard::Start();  // AnimNaNGuard=0: nao faz nada
    draw_dist::Start();
    lod_force::Start();
    prompt_fix::Start();
    camera_fix::Start();
    post_fx::Start();
    pad_shortcuts::Start();
    if (HANDLE t = CreateThread(nullptr, 0, IniWatchThread, nullptr, 0, nullptr)) {
        SetThreadPriority(t, THREAD_PRIORITY_LOWEST);
        CloseHandle(t);
    }
#ifdef _DEBUG
    if (g_cfg.debugTestCrash) {
        LOG_W("[Debug] TestCrash=1: provocando um crash de teste agora");
        *static_cast<volatile int*>(nullptr) = 0;
    }
#else
    if (g_cfg.debugTestCrash) LOG_W("[Debug] TestCrash so funciona no build Debug; ignorado");
#endif
}

}  // namespace sr2fix

// So a fase 1 roda aqui, com o lock do carregador preso: nada de LoadLibrary nem de esperar outra thread.
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        sr2fix::Phase1(inst);
    }
    // DLL_PROCESS_DETACH: nada. O resumo sai no HookExitProcess e o Windows fecha o arquivo do log.
    return TRUE;
}
