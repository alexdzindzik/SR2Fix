#include "core/config.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace sr2fix {
namespace {

std::string Trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

const std::string* Find(const IniData& ini, const char* section, const char* key) {
    auto s = ini.find(section);
    if (s == ini.end()) return nullptr;
    auto k = s->second.find(key);
    return k == s->second.end() ? nullptr : &k->second;
}

void GetBool(const IniData& ini, const char* section, const char* key, bool& out, Config& cfg) {
    const std::string* v = Find(ini, section, key);
    if (!v) return;
    std::string l = Lower(*v);
    if (l == "1" || l == "true" || l == "yes" || l == "on") { out = true; return; }
    if (l == "0" || l == "false" || l == "no" || l == "off") { out = false; return; }
    cfg.warnings.push_back("[" + std::string(section) + "] " + key + "=" + *v +
                           " invalido; usando " + (out ? "1" : "0"));
}

void GetInt(const IniData& ini, const char* section, const char* key, int& out, int lo, int hi, Config& cfg) {
    const std::string* v = Find(ini, section, key);
    if (!v) return;
    char* end = nullptr;
    long n = std::strtol(v->c_str(), &end, 10);
    if (v->empty() || *end != '\0' || n < lo || n > hi) {
        cfg.warnings.push_back("[" + std::string(section) + "] " + key + "=" + *v + " invalido (faixa " +
                               std::to_string(lo) + ".." + std::to_string(hi) + "); usando " + std::to_string(out));
        return;
    }
    out = static_cast<int>(n);
}

void GetFloat(const IniData& ini, const char* section, const char* key, float& out, float lo, float hi, Config& cfg) {
    const std::string* v = Find(ini, section, key);
    if (!v) return;
    char* end = nullptr;
    double n = std::strtod(v->c_str(), &end);
    if (v->empty() || *end != '\0' || !(n >= lo && n <= hi)) {
        cfg.warnings.push_back("[" + std::string(section) + "] " + key + "=" + *v + " invalido (faixa " +
                               std::to_string(lo) + ".." + std::to_string(hi) + "); usando " + std::to_string(out));
        return;
    }
    out = static_cast<float>(n);
}

void GetColor(const IniData& ini, const char* section, const char* key, float out[3], Config& cfg) {
    const std::string* v = Find(ini, section, key);
    if (!v) return;
    if (!ParseColor(*v, out))
        cfg.warnings.push_back("[" + std::string(section) + "] " + key + "=" + *v +
                               " invalido (use tres numeros de 0 a 4, como 0.8, 0.45, 1.0); mantendo o padrao");
}

void GetKey(const IniData& ini, const char* section, const char* key, int& out, Config& cfg) {
    const std::string* v = Find(ini, section, key);
    if (!v) return;
    int k = ParseKeyName(*v);
    if (k) out = k;
    else cfg.warnings.push_back("[" + std::string(section) + "] " + key + "=" + *v + " invalido (use F1..F24 ou 0xNN)");
}

}  // namespace

int ParseKeyName(const std::string& raw) {
    std::string s = Lower(Trim(raw));
    if (s.empty()) return 0;
    char* end = nullptr;
    if (s[0] == 'f' && s.size() >= 2 && s[1] != 'x') {
        long n = std::strtol(s.c_str() + 1, &end, 10);
        if (*end == '\0' && n >= 1 && n <= 24) return 0x70 + static_cast<int>(n) - 1;
        return 0;
    }
    long n = std::strtol(s.c_str(), &end, 0);
    if (*end != '\0' || n <= 0 || n > 0xFE) return 0;
    return static_cast<int>(n);
}

bool ParseColor(const std::string& s, float out[3]) {
    float tmp[3];
    const char* p = s.c_str();
    for (int i = 0; i < 3; ++i) {
        while (*p == ' ' || *p == '	') ++p;
        char* end = nullptr;
        double n = std::strtod(p, &end);
        if (end == p || !(n >= 0.0 && n <= 4.0)) return false;
        tmp[i] = static_cast<float>(n);
        p = end;
        while (*p == ' ' || *p == '	') ++p;
        if (i < 2) {
            if (*p != ',') return false;
            ++p;
        }
    }
    if (*p != '\0') return false;
    for (int i = 0; i < 3; ++i) out[i] = tmp[i];
    return true;
}

const char* LogLevelName(LogLevel level) {
    switch (level) {
        case LogLevel::Error: return "ERROR";
        case LogLevel::Warn: return "WARN";
        case LogLevel::Info: return "INFO";
        default: return "DEBUG";
    }
}

IniData ParseIni(const std::string& textIn) {
    IniData ini;
    std::string text = textIn;
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF) {
        text.erase(0, 3);
    }
    std::string section;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        std::string line = text.substr(pos, nl - pos);
        pos = nl + 1;
        size_t c = line.find_first_of(";#");
        if (c != std::string::npos) line.erase(c);
        line = Trim(line);
        if (line.empty()) continue;
        if (line.front() == '[') {
            size_t close = line.find(']');
            if (close != std::string::npos) section = Lower(Trim(line.substr(1, close - 1)));
            continue;
        }
        size_t eq = line.find('=');
        if (eq == std::string::npos || section.empty()) continue;
        std::string key = Lower(Trim(line.substr(0, eq)));
        if (key.empty()) continue;
        ini[section][key] = Trim(line.substr(eq + 1));  // a ultima ocorrencia vence
    }
    return ini;
}

Config ConfigFromIni(const IniData& ini) {
    Config cfg;
    GetBool(ini, "log", "enabled", cfg.logEnabled, cfg);
    if (const std::string* lv = Find(ini, "log", "level")) {
        std::string l = Lower(*lv);
        if (l == "error") cfg.logLevel = LogLevel::Error;
        else if (l == "warn") cfg.logLevel = LogLevel::Warn;
        else if (l == "info") cfg.logLevel = LogLevel::Info;
        else if (l == "debug") cfg.logLevel = LogLevel::Debug;
        else cfg.warnings.push_back("[Log] Level=" + *lv + " invalido; usando info");
    }
    GetBool(ini, "crash", "enabled", cfg.crashEnabled, cfg);
    GetBool(ini, "crash", "fulldump", cfg.crashFullDump, cfg);
    GetInt(ini, "crash", "maxdumps", cfg.crashMaxDumps, 1, 100, cfg);
    GetInt(ini, "crash", "firstchancelimit", cfg.crashFirstChanceLimit, 0, 1000, cfg);
    GetBool(ini, "timing", "enabled", cfg.timingEnabled, cfg);
    GetBool(ini, "timing", "measure", cfg.timingMeasure, cfg);
    GetInt(ini, "timing", "reportseconds", cfg.timingReportSec, 1, 600, cfg);
    GetBool(ini, "window", "enabled", cfg.windowEnabled, cfg);
    GetInt(ini, "window", "monitor", cfg.windowMonitor, 0, 16, cfg);
    GetBool(ini, "resolution", "enabled", cfg.resolutionEnabled, cfg);
    GetInt(ini, "resolution", "width", cfg.resolutionWidth, 0, 16384, cfg);
    GetInt(ini, "resolution", "height", cfg.resolutionHeight, 0, 16384, cfg);
    GetBool(ini, "framelimit", "enabled", cfg.frameLimitEnabled, cfg);
    GetInt(ini, "framelimit", "fps", cfg.frameLimitFps, 20, 240, cfg);
    GetInt(ini, "framelimit", "statsseconds", cfg.frameStatsSec, 0, 600, cfg);
    GetBool(ini, "stability", "closefileevents", cfg.ioCloseFileEvents, cfg);
    GetBool(ini, "stability", "animnanguard", cfg.animNaNGuard, cfg);
    GetBool(ini, "preload", "cachedpackages", cfg.ioCachedPackages, cfg);
    GetBool(ini, "memdiag", "enabled", cfg.memDiagEnabled, cfg);
    GetInt(ini, "memdiag", "reportseconds", cfg.memDiagReportSec, 5, 600, cfg);
    GetInt(ini, "memdiag", "spikems", cfg.memDiagSpikeMs, 20, 5000, cfg);
    GetBool(ini, "memdiag", "pools", cfg.memDiagPools, cfg);
    GetInt(ini, "memdiag", "poolreportseconds", cfg.memDiagPoolReportSec, 10, 3600, cfg);
    GetBool(ini, "diagnostics", "memtrack", cfg.memTrackEnabled, cfg);
    GetInt(ini, "diagnostics", "memtrackinterval", cfg.memTrackIntervalSec, 10, 3600, cfg);
    GetBool(ini, "diagnostics", "simstats", cfg.simStatsEnabled, cfg);
    GetInt(ini, "diagnostics", "simstatsinterval", cfg.simStatsIntervalSec, 5, 600, cfg);
    GetBool(ini, "draw", "enabled", cfg.drawEnabled, cfg);
    GetBool(ini, "draw", "tables", cfg.drawTables, cfg);
    GetKey(ini, "draw", "togglekey", cfg.drawToggleKey, cfg);
    GetBool(ini, "draw", "maxdetail", cfg.lodMax, cfg);
    GetInt(ini, "draw", "anisotropy", cfg.anisotropy, 0, 16, cfg);
    GetBool(ini, "draw", "shadernight", cfg.lodShaderNight, cfg);
    GetKey(ini, "draw", "maxdetailkey", cfg.lodToggleKey, cfg);
    GetFloat(ini, "draw", "fadescale", cfg.drawFadeScale, 0.5f, 10.0f, cfg);
    GetFloat(ini, "draw", "shadowdistance", cfg.shadowDistance, 0.0f, 1000.0f, cfg);
    GetBool(ini, "startup", "skipintro", cfg.skipIntro, cfg);
    GetBool(ini, "performance", "removegamesleep", cfg.perfRemoveGameSleep, cfg);
    GetBool(ini, "performance", "backgroundfullspeed", cfg.perfBackgroundFullSpeed, cfg);
    GetBool(ini, "performance", "fastsync", cfg.perfFastSync, cfg);
    GetBool(ini, "performance", "fastworkers", cfg.perfFastWorkers, cfg);
    GetBool(ini, "preload", "enabled", cfg.preloadEnabled, cfg);
    GetInt(ini, "preload", "minfreegb", cfg.preloadMinFreeGb, 0, 512, cfg);
    GetBool(ini, "prompts", "enabled", cfg.promptsEnabled, cfg);
    if (const std::string* b = Find(ini, "prompts", "buttons")) cfg.promptsButtons = Trim(*b);
    GetBool(ini, "files", "enabled", cfg.filesEnabled, cfg);
    if (const std::string* ms = Find(ini, "shadows", "mapsize"); ms && Lower(Trim(*ms)) == "auto") cfg.shadowMapSize = 0;
    else GetInt(ini, "shadows", "mapsize", cfg.shadowMapSize, 960, 4096, cfg);
    GetBool(ini, "shadows", "pcf", cfg.shadowPcf, cfg);
    GetBool(ini, "shadows", "soft", cfg.shadowSoft, cfg);
    GetInt(ini, "shadows", "softtaps", cfg.shadowSoftTaps, 8, 16, cfg);
    GetFloat(ini, "shadows", "softradius", cfg.shadowSoftRadius, 0.5f, 4.0f, cfg);
    GetFloat(ini, "shadows", "softbias", cfg.shadowSoftBias, 0.0f, 0.01f, cfg);
    GetBool(ini, "shadows", "softnoise", cfg.shadowSoftNoise, cfg);
    GetKey(ini, "shadows", "softtogglekey", cfg.shadowSoftToggleKey, cfg);
    GetBool(ini, "hud", "sharpfonts", cfg.hudSharpFonts, cfg);
    GetBool(ini, "hud", "fontdiag", cfg.hudFontDiag, cfg);
    if (const std::string* fs = Find(ini, "hud", "fontscale"); fs && Lower(Trim(*fs)) == "auto") cfg.hudFontScale = 0;
    else if (fs) {
        GetInt(ini, "hud", "fontscale", cfg.hudFontScale, 2, 4, cfg);
        if (cfg.hudFontScale == 3) cfg.hudFontScale = 0;
    }
    GetKey(ini, "hud", "fonttogglekey", cfg.hudFontToggleKey, cfg);
    GetBool(ini, "overlay", "enabled", cfg.overlayEnabled, cfg);
    GetBool(ini, "overlay", "notify", cfg.overlayNotify, cfg);
    GetKey(ini, "overlay", "key", cfg.overlayKey, cfg);
    GetFloat(ini, "overlay", "scale", cfg.overlayScale, 0.5f, 3.0f, cfg);
    if (const std::string* l = Find(ini, "overlay", "language")) {
        std::string v = Lower(Trim(*l));
        if (v == "auto") cfg.overlayLanguage = 0;
        else if (v == "pt-br" || v == "pt") cfg.overlayLanguage = 1;
        else if (v == "en") cfg.overlayLanguage = 2;
        else cfg.warnings.push_back("[Overlay] Language=" + *l + " invalido (Auto, pt-BR ou en); mantendo Auto");
    }
    if (const std::string* c = Find(ini, "overlay", "corner")) {
        const char* const corners[] = {"topleft", "topright", "bottomleft", "bottomright"};
        std::string v = Lower(Trim(*c));
        int found = -1;
        for (int i = 0; i < 4; ++i)
            if (v == corners[i]) found = i;
        if (found >= 0) cfg.overlayCorner = found;
        else cfg.warnings.push_back("[Overlay] Corner=" + *c + " invalido (TopLeft, TopRight, BottomLeft ou BottomRight); mantendo TopLeft");
    }
    GetBool(ini, "ssao", "enabled", cfg.ssaoEnabled, cfg);
    GetFloat(ini, "ssao", "strength", cfg.ssaoStrength, 0.0f, 1.0f, cfg);
    GetFloat(ini, "ssao", "intensity", cfg.ssaoIntensity, 0.1f, 4.0f, cfg);
    GetFloat(ini, "ssao", "radius", cfg.ssaoRadius, 0.2f, 5.0f, cfg);
    GetInt(ini, "ssao", "debug", cfg.ssaoDebug, 0, 2, cfg);
    if (const std::string* f = Find(ini, "files", "folder")) {
        std::string v = Trim(*f);
        if (v.empty() || v.find("..") != std::string::npos || v.find(':') != std::string::npos)
            cfg.warnings.push_back("[Files] Folder precisa ser uma pasta dentro da pasta do jogo; usando sr2fix_files");
        else
            cfg.filesFolder = v;
    }
    if (const std::string* m = Find(ini, "prompts", "mode")) {
        std::string l = Lower(Trim(*m));
        if (l == "auto") cfg.promptsMode = 0;
        else if (l == "pad" || l == "controle") cfg.promptsMode = 1;
        else if (l == "keyboard" || l == "teclado") cfg.promptsMode = 2;
        else cfg.warnings.push_back("[Prompts] Mode=" + *m + " invalido (auto, pad ou keyboard); usando auto");
    }
    GetBool(ini, "pad", "enabled", cfg.pad.enabled, cfg);
    {
        const char* dirs[] = {"up", "down", "left", "right"};
        int* slots[] = {&cfg.pad.up, &cfg.pad.down, &cfg.pad.left, &cfg.pad.right};
        for (int i = 0; i < 4; ++i) {
            const std::string* v = Find(ini, "pad", dirs[i]);
            if (!v) continue;
            int a = pad_shortcuts::ParseAction(v->c_str());
            if (a < 0)
                cfg.warnings.push_back(std::string("[Pad] ") + dirs[i] + "=" + *v +
                                       " invalido (camera, carcamera, color, overlay ou none); mantendo o padrao");
            else
                *slots[i] = a;
        }
    }
    GetBool(ini, "postfx", "blur", cfg.postFx.blur, cfg);
    GetInt(ini, "postfx", "bloomstrength", cfg.postFx.bloomStrength, 0, 100, cfg);
    GetBool(ini, "cutscene", "letterbox", cfg.postFx.letterbox, cfg);
    GetBool(ini, "camera", "enabled", cfg.camera.enabled, cfg);
    GetKey(ini, "camera", "togglekey", cfg.camera.toggleKey, cfg);
    GetInt(ini, "camera", "startpreset", cfg.camera.startPreset, 0, 3, cfg);
    GetFloat(ini, "camera", "fardistance", cfg.camera.farDistance, 0.5f, 3.0f, cfg);
    GetFloat(ini, "camera", "farfov", cfg.camera.farFov, -20.0f, 40.0f, cfg);
    GetFloat(ini, "camera", "shoulderoffset", cfg.camera.shoulderOffset, 0.0f, 2.0f, cfg);
    GetFloat(ini, "camera", "shoulderdistance", cfg.camera.shoulderDistance, 0.3f, 2.0f, cfg);
    GetFloat(ini, "camera", "shoulderheight", cfg.camera.shoulderHeight, -1.0f, 1.0f, cfg);
    GetBool(ini, "camera", "shouldersprintreturn", cfg.camera.shoulderSprintReturn, cfg);
    GetFloat(ini, "camera", "fov", cfg.camera.fov, -20.0f, 40.0f, cfg);
    GetInt(ini, "camera", "carrecenter", cfg.camera.carRecenter, 0, 2, cfg);
    GetBool(ini, "camera", "carslidecamera", cfg.camera.carSlideCamera, cfg);
    GetInt(ini, "camera", "carstyle", cfg.camera.carStyle, 0, 1, cfg);
    GetKey(ini, "camera", "cartogglekey", cfg.camera.carToggleKey, cfg);
    GetFloat(ini, "camera", "cardistance", cfg.camera.carDistance, 0.5f, 3.0f, cfg);
    GetFloat(ini, "camera", "carpitch", cfg.camera.carPitch, 0.0f, 2.0f, cfg);
    GetFloat(ini, "camera", "carheight", cfg.camera.carHeight, -1.0f, 2.0f, cfg);
    GetFloat(ini, "camera", "carfov", cfg.camera.carFov, -20.0f, 40.0f, cfg);
    GetBool(ini, "camera", "shake", cfg.camera.shake, cfg);
    GetFloat(ini, "camera", "shakestart", cfg.camera.shakeStart, 0.0f, 400.0f, cfg);
    GetFloat(ini, "camera", "shakefull", cfg.camera.shakeFull, 1.0f, 500.0f, cfg);
    GetFloat(ini, "camera", "shakeamount", cfg.camera.shakeAmount, 0.0f, 0.5f, cfg);
    GetBool(ini, "color", "enabled", cfg.colorEnabled, cfg);
    GetKey(ini, "color", "togglekey", cfg.colorToggleKey, cfg);
    GetFloat(ini, "color", "strength", cfg.colorStrength, 0.0f, 1.0f, cfg);
    GetFloat(ini, "color", "saturation", cfg.colorSaturation, 0.0f, 3.0f, cfg);
    GetFloat(ini, "color", "vibrance", cfg.colorVibrance, 0.0f, 2.0f, cfg);
    GetFloat(ini, "color", "contrast", cfg.colorContrast, 0.5f, 2.0f, cfg);
    GetFloat(ini, "color", "exposure", cfg.colorExposure, 0.25f, 4.0f, cfg);
    GetColor(ini, "color", "skycolor", cfg.colorSky, cfg);
    GetFloat(ini, "color", "skyamount", cfg.colorSkyAmount, 0.0f, 1.0f, cfg);
    GetFloat(ini, "color", "skythreshold", cfg.colorSkyThreshold, 0.0f, 1.0f, cfg);
    GetFloat(ini, "color", "skysoftness", cfg.colorSkySoftness, 0.01f, 1.0f, cfg);
    GetFloat(ini, "color", "skybluebias", cfg.colorSkyBlueBias, 0.0f, 1.0f, cfg);
    GetColor(ini, "color", "shadowcolor", cfg.colorShadow, cfg);
    GetFloat(ini, "color", "shadowamount", cfg.colorShadowAmount, 0.0f, 1.0f, cfg);

    GetBool(ini, "night", "tables", cfg.nightTables, cfg);
    GetFloat(ini, "night", "sky", cfg.nightSky, 0.0f, 1.0f, cfg);
    GetFloat(ini, "night", "bloom", cfg.nightBloom, 0.25f, 4.0f, cfg);
    GetFloat(ini, "night", "glares", cfg.nightGlares, 0.25f, 3.0f, cfg);
    GetFloat(ini, "night", "shadowdistance", cfg.nightShadowDistance, 0.0f, 500.0f, cfg);
    GetBool(ini, "night", "grade", cfg.nightGrade, cfg);
    GetFloat(ini, "night", "gradestrength", cfg.nightGradeStrength, 0.0f, 1.0f, cfg);
    GetColor(ini, "night", "gradetint", cfg.nightGradeTint, cfg);
    GetFloat(ini, "night", "gradetintamount", cfg.nightGradeTintAmount, 0.0f, 1.0f, cfg);
    GetFloat(ini, "night", "gradecrush", cfg.nightGradeCrush, 0.0f, 1.0f, cfg);
    GetFloat(ini, "night", "gradesaturation", cfg.nightGradeSaturation, 0.0f, 2.0f, cfg);
    GetFloat(ini, "night", "gradekeepwarm", cfg.nightGradeKeepWarm, 0.0f, 1.0f, cfg);
    GetBool(ini, "debug", "testcrash", cfg.debugTestCrash, cfg);
    return cfg;
}

Config LoadConfig(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        Config cfg;
        cfg.warnings.push_back("sr2fix.ini nao encontrado; usando os padroes");
        return cfg;
    }
    std::string text;
    LARGE_INTEGER size{};
    if (GetFileSizeEx(h, &size) && size.QuadPart > 0 && size.QuadPart < (1 << 20)) {
        text.resize(static_cast<size_t>(size.QuadPart));
        DWORD read = 0;
        if (!ReadFile(h, &text[0], static_cast<DWORD>(text.size()), &read, nullptr)) read = 0;
        text.resize(read);
    }
    CloseHandle(h);
    Config cfg = ConfigFromIni(ParseIni(text));
    cfg.fileFound = true;
    return cfg;
}

}  // namespace sr2fix
