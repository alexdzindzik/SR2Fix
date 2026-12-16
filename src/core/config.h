#pragma once
#include <map>
#include <string>
#include <vector>

#include "fixes/camera_fix.h"
#include "fixes/post_fx.h"
#include "fixes/pad_shortcuts.h"

namespace sr2fix {

enum class LogLevel { Error = 0, Warn = 1, Info = 2, Debug = 3 };

struct Config {
    // [Log]
    bool logEnabled = true;
    LogLevel logLevel = LogLevel::Info;
    // [Crash]
    bool crashEnabled = true;
    bool crashFullDump = false;
    int crashMaxDumps = 10;
    int crashFirstChanceLimit = 32;   // 0 = nao registra excecoes de primeira chance
    // Marcos futuros: todos desligados por padrao
    bool timingEnabled = false;
    bool timingMeasure = false;       // Marco 2: so mede, nao altera nada
    int timingReportSec = 10;
    bool windowEnabled = false;
    int windowMonitor = 0;            // 0 = monitor onde a janela abrir
    bool resolutionEnabled = false;
    int resolutionWidth = 0;          // 0 = resolucao atual do monitor
    int resolutionHeight = 0;
    bool frameLimitEnabled = false;
    int frameLimitFps = 60;
    int frameStatsSec = 0;            // 0 = sem estatistica de frame time
    bool ioCachedPackages = true;     // [Preload] CachedPackages
    bool ioCloseFileEvents = false;   // [Stability] CloseFileEvents
    bool animNaNGuard = true;         // [Stability] AnimNaNGuard (correcao de crash: ligado por padrao)
    bool memDiagEnabled = false;
    int memDiagReportSec = 30;
    int memDiagSpikeMs = 50;
    bool memDiagPools = true;         // pools de memoria do jogo (com MemDiag ligado)
    int memDiagPoolReportSec = 60;
    // [Diagnostics] medidor de memoria por pool (desligado por padrao)
    bool memTrackEnabled = false;
    int memTrackIntervalSec = 60;
    // [Diagnostics] medicao do laco do jogo e do passo da fisica (desligado por padrao)
    bool simStatsEnabled = false;
    int simStatsIntervalSec = 30;
    // [Draw] distancia de desenho
    bool drawEnabled = false;
    float drawFadeScale = 2.0f;
    bool drawTables = true;  // usa sr2fix_files\lod (tabelas de LOD geradas por tools/lod_files.py)
    int drawToggleKey = 0x7A;         // F11
    int anisotropy = 16;              // filtro anisotropico (0/1 = como o jogo)
    bool lodMax = false;              // modelos sempre no detalhe maximo
    bool lodShaderNight = false;      // shaders a noite no nivel do dia
    int lodToggleKey = 0x76;          // F7 (F10 e da cor, F11 da distancia)
    float shadowDistance = 0.0f;      // [Draw] ShadowDistance; 0 = padrao do jogo
    // [Files] pasta de arquivos soltos que substituem os do jogo
    bool filesEnabled = true;
    std::string filesFolder = "sr2fix_files";
    // [Shadows] mapa de sombras
    int shadowMapSize = 0;            // 0 = Auto (ver AutoShadowMapSize); o jogo usa 960; 960 = sem mudanca
    bool shadowPcf = true;            // filtro 2x2 da placa nas bordas
    // Borda suave: shader nosso no lugar do combinador de sombras do jogo (ver shadow_soft.hlsl)
    bool shadowSoft = false;          // desligada ate a aprovacao pelas fotos
    int shadowSoftTaps = 12;          // 8, 12 ou 16 leituras
    float shadowSoftRadius = 1.5f;    // raio em texels do mapa
    float shadowSoftBias = 0.0002f;   // vies extra por texel de raio
    bool shadowSoftNoise = true;      // gira o disco por pixel
    int shadowSoftToggleKey = 0x75;   // F6: liga/desliga ao vivo
    bool hudSharpFonts = false;       // [HUD] SharpFonts: desligada ate a aprovacao pelas fotos
    bool hudFontDiag = false;         // [HUD] FontDiag: so registra como o jogo carrega as fontes
    int hudFontScale = 0;             // 0 = Auto, 2 ou 4
    int hudFontToggleKey = 0x74;      // F5
    // [SSAO] oclusao ambiente propria
    bool ssaoEnabled = true;
    float ssaoStrength = 1.0f;
    float ssaoIntensity = 2.0f;
    float ssaoRadius = 1.0f;
    int ssaoDebug = 0;
    // [Startup]
    bool perfRemoveGameSleep = true;  // [Performance] RemoveGameSleep
    bool perfBackgroundFullSpeed = true;  // [Performance] BackgroundFullSpeed
    bool perfFastSync = true;             // [Performance] FastSync
    bool perfFastWorkers = true;          // [Performance] FastWorkers
    bool preloadEnabled = true;           // [Preload] Enabled
    int preloadMinFreeGb = 8;             // [Preload] MinFreeGB
    bool skipIntro = true;            // pula os videos de logo (THQ, Volition)
    // [Prompts] botoes do controle nos prompts
    bool promptsEnabled = false;
    int promptsMode = 0;              // 0 auto, 1 sempre controle, 2 desligado
    std::string promptsButtons = "14:B";  // comando:botao, quando o jogo liga o comando ao botao errado
    // [PostFX] e [Cutscene]
    post_fx::Settings postFx;
    // [Camera]
    camera_fix::Settings camera;
    pad_shortcuts::Settings pad;
    // [Color] gradacao de cor (estilo SR1)
    bool colorEnabled = false;
    int colorToggleKey = 0x79;        // F10
    float colorStrength = 1.0f;
    float colorSaturation = 1.25f;
    float colorVibrance = 0.35f;
    float colorContrast = 1.08f;
    float colorExposure = 1.0f;
    float colorSky[3] = {0.80f, 0.45f, 1.00f};
    float colorSkyAmount = 0.35f;
    float colorSkyThreshold = 0.55f;
    float colorSkySoftness = 0.30f;
    float colorSkyBlueBias = 0.5f;    // 0 = qualquer area clara; 1 = so areas bem azuladas
    float colorShadow[3] = {0.55f, 0.45f, 0.65f};
    float colorShadowAmount = 0.15f;

    // [Night] noites mais bonitas (item 4). Tudo desligado por padrao.
    bool nightTables = false;          // usa sr2fix_files\noite (gerada por tools/night_files.py)
    float nightSky = 0.0f;             // A: forca da noite azul-escura (0..1) - lida pelo gerador
    float nightBloom = 1.0f;           // B: multiplicador do bloom da noite - lida pelo gerador
    float nightGlares = 1.0f;          // B: multiplicador do brilho das lampadas - lida pelo gerador
    float nightShadowDistance = 0.0f;  // D: Night_Shadow_Dist em metros (0 = jogo) - lida pelo gerador
    bool nightGrade = false;           // C: gradacao so de noite (shader do [Color], tecla do [Color])
    float nightGradeStrength = 1.0f;
    float nightGradeTint[3] = {0.35f, 0.45f, 0.85f};  // tom das areas escuras
    float nightGradeTintAmount = 0.35f;
    float nightGradeCrush = 0.25f;     // pretos mais fundos (0 = nada)
    float nightGradeSaturation = 1.1f;
    float nightGradeKeepWarm = 1.0f;   // 1 = luzes quentes (amarelas/laranja) ficam como estao
    // [Overlay] avisos na tela e painel das funcoes (F4 / Back + D-pad para baixo)
    bool overlayEnabled = true;
    bool overlayNotify = true;
    int overlayKey = 0x73;  // F4
    int overlayCorner = 0;  // 0 TopLeft, 1 TopRight, 2 BottomLeft, 3 BottomRight
    float overlayScale = 1.0f;
    int overlayLanguage = 0;  // 0 Auto (idioma do Windows), 1 pt-BR, 2 en
    // [Debug] (so vale em build Debug)
    bool debugTestCrash = false;

    bool fileFound = false;
    std::vector<std::string> warnings;  // valores invalidos, registrados no log depois
};

// Secao e chave em minusculas.
using IniData = std::map<std::string, std::map<std::string, std::string>>;

IniData ParseIni(const std::string& text);
Config ConfigFromIni(const IniData& ini);
Config LoadConfig(const std::wstring& path);

const char* LogLevelName(LogLevel level);

// "F10", "F1".."F24", "0x79" ou "121" -> codigo de tecla virtual; 0 se invalido.
int ParseKeyName(const std::string& s);
// "0.8, 0.45, 1.0" -> 3 floats em 0..4; false se invalido.
bool ParseColor(const std::string& s, float out[3]);

// [Shadows] MapSize=Auto: 4096 quando o processo tem 4 GB de espaco de 32 bits (exe GOG, com LAA) e 2048 quando tem
// 2 GB (exe Steam, ja no limite com 2048). Medido em 15/12/2026: no GOG 4096 nao muda o espaco usado; no Steam o
// maior bloco livre cai de 62 para 46 MB. Um numero no ini vale sempre.
inline int AutoShadowMapSize(int configured, unsigned long long totalVirtualMb) {
    if (configured > 0) return configured;
    return totalVirtualMb > 3072 ? 4096 : 2048;
}

}  // namespace sr2fix
