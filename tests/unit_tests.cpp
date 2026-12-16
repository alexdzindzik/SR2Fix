// Testes unitarios sem framework externo. Rodam em pasta temporaria.
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core/config.h"
#include "core/log.h"
#include "core/patch_rules.h"
#include "fixes/camera_rules.h"
#include "fixes/car_recenter.h"
#include "fixes/post_fx.h"
#include "fixes/debug_vars.h"
#include "fixes/diag_math.h"
#include "fixes/font_hd_math.h"
#include "fixes/night_math.h"
#include "fixes/ini_edit.h"
#include "fixes/io_rules.h"
#include "core/patch.h"
#include "fixes/overlay_items.h"
#include "fixes/toggle_rules.h"
#include "fixes/overlay_menu.h"
#include "fixes/pacing_math.h"
#include "fixes/pad_rules.h"
#include "fixes/kbm_rules.h"
#include "fixes/pool_rules.h"
#include "fixes/mem_track.h"
#include "fixes/mem_track_rules.h"
#include "fixes/shadow_soft_math.h"
#include "fixes/sim_stats_math.h"
#include "fixes/anim_guard.h"
#include "fixes/loose_rules.h"
#include "fixes/prompt_rules.h"
#include "fixes/qpc_math.h"
#include "fixes/res_table.h"
#include "fixes/window_fix.h"

using namespace sr2fix;

static int g_failures = 0;
static int g_checks = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            std::printf("FALHOU %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
        }                                                                        \
    } while (0)

static std::wstring TempDir() {
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring dir = std::wstring(tmp) + L"sr2fix_unit_" + std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

static std::string ReadAll(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    std::string s(1 << 16, '\0');
    DWORD n = 0;
    ReadFile(h, &s[0], static_cast<DWORD>(s.size()), &n, nullptr);
    CloseHandle(h);
    s.resize(n);
    return s;
}

static void WriteAll(const std::wstring& path, const std::string& text) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD n = 0;
    WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &n, nullptr);
    CloseHandle(h);
}

static void TestParseIni() {
    IniData ini = ParseIni("\xEF\xBB\xBF; comentario\r\n[Log]\r\n  Enabled = 0 ; desliga\r\nLevel=DEBUG\r\n\r\n"
                           "[Crash]\nMaxDumps=5\n# outro comentario\nsem_igual\n=sem_chave\n[ FrameLimit ]\nFps=144\n"
                           "chave_fora=1\n[Log]\nLevel=warn\n");
    CHECK(ini["log"]["enabled"] == "0");
    CHECK(ini["log"]["level"] == "warn");      // a ultima ocorrencia vence
    CHECK(ini["crash"]["maxdumps"] == "5");
    CHECK(ini["framelimit"]["fps"] == "144");
    CHECK(ini["crash"].count("sem_igual") == 0);
    CHECK(ini.count("") == 0);
}

static void TestDefaults() {
    Config c = ConfigFromIni(ParseIni(""));
    CHECK(c.logEnabled);
    CHECK(c.logLevel == LogLevel::Info);
    CHECK(c.crashEnabled);
    CHECK(!c.crashFullDump);
    CHECK(c.crashMaxDumps == 10);
    CHECK(!c.timingEnabled && !c.windowEnabled && !c.frameLimitEnabled && !c.memDiagEnabled);
    CHECK(c.frameLimitFps == 60);
    CHECK(c.frameStatsSec == 0);
    CHECK(c.warnings.empty());
}

static void TestValuesAndInvalid() {
    Config c = ConfigFromIni(ParseIni("[Log]\nEnabled=off\nLevel=verbose\n[Crash]\nFullDump=true\nMaxDumps=0\n"
                                      "[FrameLimit]\nEnabled=yes\nFps=abc\n[Window]\nMonitor=2\n[Timing]\nEnabled=talvez\n"));
    CHECK(!c.logEnabled);
    CHECK(c.logLevel == LogLevel::Info);   // invalido -> padrao
    CHECK(c.crashFullDump);
    CHECK(c.crashMaxDumps == 10);          // fora da faixa -> padrao
    CHECK(c.frameLimitEnabled);
    CHECK(c.frameLimitFps == 60);          // nao numerico -> padrao
    CHECK(c.windowMonitor == 2);
    CHECK(!c.timingMeasure);
    CHECK(ConfigFromIni(ParseIni("[Timing]\nMeasure=1\nReportSeconds=5")).timingMeasure);
    CHECK(ConfigFromIni(ParseIni("[Timing]\nReportSeconds=5")).timingReportSec == 5);
    CHECK(!c.timingEnabled);
    CHECK(c.warnings.size() == 4);
}

static void TestLoadConfigFile() {
    std::wstring dir = TempDir();
    Config missing = LoadConfig(dir + L"\\nao_existe.ini");
    CHECK(!missing.fileFound);
    CHECK(missing.warnings.size() == 1);
    WriteAll(dir + L"\\t.ini", "[Crash]\r\nMaxDumps=3\r\n");
    Config c = LoadConfig(dir + L"\\t.ini");
    CHECK(c.fileFound);
    CHECK(c.crashMaxDumps == 3);
}

static void TestFormatLine() {
    SYSTEMTIME t{};
    t.wYear = 2026; t.wMonth = 12; t.wDay = 6; t.wHour = 9; t.wMinute = 5; t.wSecond = 7; t.wMilliseconds = 42;
    char buf[256];
    log::FormatLine(buf, sizeof(buf), t, 1234, LogLevel::Warn, "ola");
    CHECK(std::strcmp(buf, "[2026-12-06 09:05:07.042][T 1234][WARN ] ola\r\n") == 0);
    std::string big(1000, 'x');
    char shortBuf[64];
    int n = log::FormatLine(shortBuf, sizeof(shortBuf), t, 1, LogLevel::Info, big.c_str());
    CHECK(n == 63);
    CHECK(shortBuf[61] == '\r' && shortBuf[62] == '\n');
}

static void TestLogFile() {
    std::wstring dir = TempDir();
    std::wstring path = dir + L"\\t.log";
    CHECK(log::Open(path, LogLevel::Info));
    LOG_I("linha %d", 1);
    LOG_D("nao deve aparecer");
    LOG_E("erro %s", "x");
    std::string text = ReadAll(path);  // sem fechar: prova que nada fica em buffer
    CHECK(text.find("[INFO ] linha 1") != std::string::npos);
    CHECK(text.find("nao deve aparecer") == std::string::npos);
    CHECK(text.find("[ERROR] erro x") != std::string::npos);
    log::Close();
    CHECK(log::Open(path, LogLevel::Debug));  // rotaciona
    LOG_D("segunda sessao");
    log::Close();
    CHECK(ReadAll(dir + L"\\t.prev.log").find("linha 1") != std::string::npos);
    CHECK(ReadAll(path).find("segunda sessao") != std::string::npos);
    CHECK(ReadAll(path).find("linha 1") == std::string::npos);
}

static void TestQpcMath() {
    using namespace qpc_math;
    CHECK(!NeedsNormalization(10000000));
    CHECK(!NeedsNormalization(3000000000LL));
    CHECK(NeedsNormalization(3579545));
    CHECK(NeedsNormalization(9999999));
    CHECK(SpeedError(10000000) == 1.0);
    CHECK(SpeedError(3579545) > 1.19 && SpeedError(3579545) < 1.20);   // 3 ticks/us em vez de 3,58
    // 1 segundo real vira exatamente 10.000.000 na escala nova, para qualquer frequencia
    CHECK(Scale(1000 + 3579545, 1000, 3579545) == kTargetFreq);
    CHECK(Scale(5 + 9999999LL * 3600, 5, 9999999) == kTargetFreq * 3600);  // 1 hora, sem deriva
    CHECK(Scale(0, 0, 3579545) == 0);
    CHECK(Scale(10, 20, 3579545) == 0);                                   // nunca negativo
    // monotono e sem estouro com contador grande (meses de uptime a 3 GHz)
    int64_t f = 3000000007LL, big = f * 86400LL * 90;
    CHECK(Scale(big + 1, 0, f) >= Scale(big, 0, f));
    CHECK(Scale(big, 0, f) == kTargetFreq * 86400LL * 90);
}

static void TestMonitorPick() {
    using namespace window_fix;
    CHECK(DisplayNumber(L"\\\\.\\DISPLAY2") == 2);
    CHECK(DisplayNumber(L"\\\\.\\DISPLAY12") == 12);
    CHECK(DisplayNumber(L"lixo") == 0);
    std::vector<MonitorDesc> m = {{L"\\\\.\\DISPLAY1", {0, 0, 2560, 1440}, true},
                                  {L"\\\\.\\DISPLAY2", {-2560, 0, 0, 1440}, false}};
    CHECK(PickMonitor(m, 2, 0) == 1);   // pedido explicito
    CHECK(PickMonitor(m, 1, 1) == 0);
    CHECK(PickMonitor(m, 7, 1) == 1);   // inexistente -> monitor da janela
    CHECK(PickMonitor(m, 0, -1) == 0);  // sem janela -> principal
    CHECK(PickMonitor({}, 2, 0) == -1);
}

static void TestPacing() {
    using namespace pacing;
    const int64_t f = 10000000;
    CHECK(PeriodTicks(f, 60) == 166667);
    CHECK(PeriodTicks(f, 144) == 69444);
    CHECK(PeriodTicks(f, 0) == 0);
    // primeiro quadro: sem espera
    CHECK(NextDeadline(0, 500, 1000) == 500);
    // ritmo normal: o prazo avanca exatamente um periodo, mesmo que o quadro tenha chegado cedo
    CHECK(NextDeadline(10000, 10300, 1000) == 11000);
    // atraso pequeno (menos de um periodo): mantem o ritmo, sem espera neste quadro
    CHECK(NextDeadline(10000, 11500, 1000) == 11000);
    // atraso grande (carregamento, Alt+Tab): recomeca do agora, sem rajada
    CHECK(NextDeadline(10000, 50000, 1000) == 50000);
    // 60 quadros seguidos a 60 fps somam 1 s com erro < 1 tick por quadro
    int64_t d = NextDeadline(0, 1, PeriodTicks(f, 60));
    for (int i = 0; i < 60; ++i) d = NextDeadline(d, d, PeriodTicks(f, 60));
    CHECK(d - 1 >= f - 60 && d - 1 <= f + 60);
    CHECK(SleepTicks(5000, 10000) == 0);
    CHECK(SleepTicks(30000, 10000) == 20000);
    CHECK(TicksTo100ns(f, f) == 10000000);
    CHECK(TicksTo100ns(3579545, 3579545) == 10000000);
    CHECK(TicksTo100ns(3000000000LL * 4000, 3000000000LL) == 40000000000LL);  // sem estouro

    FrameStats e = Compute({});
    CHECK(e.count == 0 && e.fps == 0);
    std::vector<double> ms(99, 16.0);
    ms.push_back(50.0);                       // uma travada
    FrameStats s = Compute(ms);
    CHECK(s.count == 100);
    CHECK(s.p50Ms == 16.0 && s.maxMs == 50.0 && s.minMs == 16.0);
    CHECK(s.p99Ms == 16.0);                   // 99 de 100 quadros em 16 ms
    CHECK(s.spikes == 1);
    CHECK(s.fps > 61.0 && s.fps < 61.5);      // 100 quadros em 1634 ms
    CHECK(s.stdevMs > 3.0 && s.stdevMs < 3.6);
}

static void TestResTable() {
    using namespace res_table;
    // tabela como no jogo, cercada de outros dados
    std::vector<uint8_t> mem(4096, 0xCC);
    uint8_t pat[kCount * 8];
    BuildPattern(pat);
    std::memcpy(&mem[1000], pat, sizeof(pat));
    size_t off = 0;
    CHECK(Find(mem.data(), mem.size(), &off) == 1);
    CHECK(off == 1000);
    std::memcpy(&mem[2000], pat, sizeof(pat));
    CHECK(Find(mem.data(), mem.size(), &off) == 2);  // ambiguo: o fix nao mexe
    CHECK(Find(mem.data(), 10, &off) == 0);
    CHECK(SlotFor(kWidths, kHeights, 2560, 1440) == kCount - 1);
    CHECK(SlotFor(kWidths, kHeights, 1920, 1080) == -1);  // ja existe
    CHECK(kWidths[kCount - 1] == 2048 && kHeights[kCount - 1] == 1536);
    // rotulo do menu: ASCII e UTF-16, so com o terminador logo depois
    uint8_t lua[] = {9, 0, 0, 0, '2', '0', '4', '8', 'x', '1', '5', '3', '6', 0,
                     '2', '0', '4', '8', 'x', '1', '5', '3', '6', '0', 0,  // "2048x15360": nao e o rotulo
                     '2', 0, '0', 0, '4', 0, '8', 0, 'x', 0, '1', 0, '5', 0, '3', 0, '6', 0, 0, 0};
    CHECK(ReplaceLabel(lua, sizeof(lua), "2560x1440") == 2);
    CHECK(std::memcmp(lua + 4, "2560x1440", 9) == 0);
    CHECK(std::memcmp(lua + 14, "2048x15360", 10) == 0);
    CHECK(lua[25] == '2' && lua[27] == '5' && lua[29] == '6' && lua[41] == '0' && lua[42] == 0);
    CHECK(ReplaceLabel(lua, sizeof(lua), "3440x1440x") == 0);
}

static void TestDiag() {
    using namespace diag;
    const uint64_t mb = 1024 * 1024;
    VaSummary s;
    s.Add(0x1000, 900 * mb);
    s.Add(0x2000, 300 * mb);
    s.Add(0x10000, 500 * mb);
    s.Add(0x10000, 348 * mb);
    CHECK(s.Used() == 1200 * mb && s.free == 848 * mb && s.largestFree == 500 * mb && s.freeBlocks == 2);
    CHECK(VaAlert(s) == 0);
    VaSummary frag;
    frag.Add(0x1000, 1200 * mb);
    for (int i = 0; i < 100; ++i) frag.Add(0x10000, 8 * mb);  // 800 MB livres, mas em pedacos de 8 MB
    CHECK(VaAlert(frag) == 2);
    VaSummary full;
    full.Add(0x1000, 1750 * mb);
    full.Add(0x10000, 200 * mb);
    CHECK(VaAlert(full) == 1);
    VaSummary big;  // exe com 4 GB: 1900 MB usados nao e alerta
    big.Add(0x1000, 1900 * mb);
    big.Add(0x10000, 2196 * mb);
    CHECK(VaAlert(big) == 0);

    SpikeDetector d(60);
    for (int i = 0; i < 29; ++i) CHECK(!d.Feed(16.7, 50, 3.0));
    CHECK(!d.Feed(200, 50, 3.0));        // ainda sem historico suficiente (30 quadros)
    for (int i = 0; i < 40; ++i) d.Feed(16.7, 50, 3.0);
    double med = 0;
    CHECK(d.Feed(80, 50, 3.0, &med));    // 80 ms com mediana 16,7: travada
    CHECK(med > 16.6 && med < 16.8);
    CHECK(!d.Feed(40, 50, 3.0));         // abaixo do minimo
    CHECK(CpuPercent(10000000, 1.0) == 100.0);
    CHECK(CpuPercent(5000000, 2.0) == 25.0);
}

static void TestIoRules() {
    using io_rules::IsFileEvent;
    // como no jogo: CreateFileA retorna em 0xC18296, CreateEventW(NULL, TRUE, FALSE, NULL) em 0xC182D2
    CHECK(IsFileEvent(0xC18296, 0xC182D2, false, true, false, false));
    CHECK(!IsFileEvent(0xC18296, 0xC182D2, false, false, false, false));  // auto-reset: outro uso
    CHECK(!IsFileEvent(0xC18296, 0xC182D2, false, true, true, false));    // ja sinalizado
    CHECK(!IsFileEvent(0xC18296, 0xC182D2, false, true, false, true));    // com nome
    CHECK(!IsFileEvent(0xC18296, 0xC182D2, true, true, false, false));    // com atributos
    CHECK(!IsFileEvent(0xC18296, 0xBF2E85, false, true, false, false));   // outra funcao
    CHECK(!IsFileEvent(0, 0xC182D2, false, true, false, false));
}

static void TestColorConfig() {
    CHECK(ParseKeyName("F10") == 0x79);
    CHECK(ParseKeyName(" f1 ") == 0x70);
    CHECK(ParseKeyName("F24") == 0x87);
    CHECK(ParseKeyName("F25") == 0);
    CHECK(ParseKeyName("0x79") == 0x79);
    CHECK(ParseKeyName("121") == 121);
    CHECK(ParseKeyName("abc") == 0);
    CHECK(ParseKeyName("") == 0);
    float c[3] = {9, 9, 9};
    CHECK(ParseColor("0.8, 0.45, 1.0", c) && c[0] == 0.8f && c[1] == 0.45f && c[2] == 1.0f);
    CHECK(ParseColor("1,1,1", c) && c[2] == 1.0f);
    float d[3] = {7, 7, 7};
    CHECK(!ParseColor("1, 1", d) && d[0] == 7);
    CHECK(!ParseColor("1, 1, 1, 1", d));
    CHECK(!ParseColor("1, -1, 1", d));
    CHECK(!ParseColor("1, 5, 1", d));
    IniData ini = ParseIni("[Color]\nEnabled=1\nSaturation=1.5\nSkyColor=1, 0.5, 1\nContrast=9\n");
    Config cfg = ConfigFromIni(ini);
    CHECK(cfg.colorEnabled && cfg.colorSaturation == 1.5f && cfg.colorSky[1] == 0.5f);
    CHECK(cfg.colorContrast == 1.08f && !cfg.warnings.empty());  // fora da faixa: mantem o padrao e avisa
}

static void TestDebugVars() {
    using namespace debug_vars;
    // setter como no jogo: mov eax,[esp+4]; fld [eax+8]; fstp [0x00E996B4]; ret
    const uint8_t setter[] = {0x8B, 0x44, 0x24, 0x04, 0xD9, 0x40, 0x08, 0xD9, 0x1D, 0xB4, 0x96, 0xE9, 0x00, 0xC3};
    uint32_t a = 0;
    CHECK(ParseFloatSetter(setter, sizeof(setter), &a) && a == 0x00E996B4);
    uint8_t bad[sizeof(setter)];
    std::memcpy(bad, setter, sizeof(bad));
    bad[13] = 0xCC;
    CHECK(!ParseFloatSetter(bad, sizeof(bad), &a));
    CHECK(!ParseFloatSetter(setter, 10, &a));
    // texto: precisa de \0 antes e depois, e uma unica copia
    const char txt[] = "\0Far Clip\0City Render Fade Dist Scale\0XCity Render Fade Dist Scale\0";
    const uint8_t* b = reinterpret_cast<const uint8_t*>(txt);
    CHECK(FindString(b, sizeof(txt), 0x1000, "City Render Fade Dist Scale") == 0x1000 + 10);
    CHECK(FindString(b, sizeof(txt), 0x1000, "Far Clip") == 0x1001);
    CHECK(FindString(b, sizeof(txt), 0x1000, "Clip") == 0);
    // tabela {nome, setter, tipo}
    const uint32_t table[] = {0xE0D6D0, 0x6D81E0, 1, 0xE0D6B4, 0x6D81F0, 2, 0xE0D6A0, 0x6D76B0, 2};
    const uint8_t* tb = reinterpret_cast<const uint8_t*>(table);
    CHECK(FindEntry(tb, sizeof(table), 0xE0D6B4, kTypeFloat) == 0x6D81F0);
    CHECK(FindEntry(tb, sizeof(table), 0xE0D6D0, kTypeFloat) == 0);  // tipo errado
    CHECK(FindEntry(tb, sizeof(table), 0x123456, kTypeFloat) == 0);
}

static void TestPromptRules() {
    using namespace prompt_rules;
    CHECK(std::strcmp(PadImage(0), "ui_ctrl_360_btn_a") == 0);
    CHECK(std::strcmp(PadImage(3), "ui_ctrl_360_btn_y") == 0);
    CHECK(std::strcmp(PadImage(7), "ui_ctrl_360_btn_start") == 0);
    CHECK(std::strcmp(PadImage(11), "ui_ctrl_360_btn_rt") == 0);
    CHECK(std::strcmp(PadImage(17), "ui_ctrl_360_dpad_u") == 0);
    CHECK(PadImage(-1) == nullptr && PadImage(12) == nullptr && PadImage(20) == nullptr);
    const int wasd[] = {17, 19, 18, 16};
    CHECK(std::strcmp(GroupImage(wasd, 4), "ui_ctrl_360_dpad_n") == 0);
    const int mixed[] = {-1, 3};
    CHECK(std::strcmp(GroupImage(mixed, 2), "ui_ctrl_360_btn_y") == 0);
    const int none[] = {-1};
    CHECK(GroupImage(none, 1) == nullptr);
    // como no jogo: cmp eax,57h / jae +7 / mov edi,[eax*8+0234E778h]
    const uint8_t code[] = {0x90, 0x83, 0xF8, 0x57, 0x73, 0x07, 0x8B, 0x3C, 0xC5, 0x78, 0xE7, 0x34, 0x02, 0x90};
    uint32_t table = 0, count = 0;
    CHECK(FindBindTable(code, sizeof(code), &table, &count) && table == 0x0234E778 && count == 0x57);
    CHECK(!FindBindTable(code, 8, &table, &count));
    const uint8_t fn[] = {0xC3, 0xCC, 0xCC, 0x81, 0xEC, 0x74, 0x04, 0x00, 0x00, 0x68};
    CHECK(FuncStart(fn, 9, 16) == 3);
    CHECK(FuncStart(fn, 9, 2) == 0);
}

static void TestCameraRules() {
    using namespace camera_rules;
    // como na memoria do jogo: exterior close, interior close, um de veiculo
    const Submode ext = {{0, 1.7f, 0}, -0.6545f, 1.134f, 58, 0.1562f, 4.049f, 1, 0, 0};
    const Submode intc = {{0, 1.7f, 0}, -0.6545f, 1.134f, 50, 0.1781f, 3.556f, 1, 0, 0.25f};
    const Submode veh = {{0, 1.3f, 0}, -0.6109f, 0.9599f, 50, 0.1853f, 8.139f, 1, 0, 0};
    CHECK(IsSubmode(ext) && IsSubmode(intc) && IsSubmode(veh));
    CHECK(IsOnFoot(ext) && IsOnFoot(intc) && !IsOnFoot(veh));
    Submode bad = ext;
    bad.fov = 500;
    CHECK(!IsSubmode(bad));
    uint8_t buf[4 + 3 * 44 + 8] = {};
    std::memcpy(buf + 4, &ext, 44);
    std::memcpy(buf + 48, &intc, 44);
    std::memcpy(buf + 92, &veh, 44);
    size_t span = 0, n = 0;
    CHECK(FindList(buf, sizeof(buf), &span, &n) == 4 && n == 3 && span == 3);
    // entrada invalida no meio da lista
    uint8_t buf2[4 + 4 * 44] = {};
    std::memcpy(buf2 + 4, &ext, 44);
    std::memcpy(buf2 + 4 + 44, &bad, 44);
    std::memcpy(buf2 + 4 + 88, &intc, 44);
    std::memcpy(buf2 + 4 + 132, &veh, 44);
    CHECK(FindList(buf2, sizeof(buf2), &span, &n) == 4 && n == 3 && span == 4);
    Submode farS = Apply(ext, Preset{1.4f, 10, 0, 0});
    CHECK(std::fabs(farS.dist - 4.049f * 1.4f) < 1e-4f && farS.fov == 68 && farS.xShift == 0);
    Submode left = Apply(intc, Preset{0.8f, 0, -0.6f, -0.1f});
    CHECK(std::fabs(left.xShift + 0.35f) < 1e-5f && std::fabs(left.lookat[1] - 1.6f) < 1e-5f);
    CHECK(Apply(ext, Preset{1, 100, 0, 0}).fov == 120);
    CHECK(IsCar(veh) && !IsCar(ext) && !IsCar(intc));
    Submode car = Apply(veh, Preset{1.2f, 5, 0, 0.3f, 0.4f});
    CHECK(std::fabs(car.pitch - 0.1853f * 0.4f) < 1e-5f && car.fov == 55 && std::fabs(car.lookat[1] - 1.6f) < 1e-5f);
    CHECK(Apply(ext, Preset{1.4f, 10, 0, 0}).pitch == ext.pitch);
    // corrida: transicao curta + flag; os de andar e os de veiculo nao
    const Submode sprint = {{0, 1.7f, 0}, -0.6545f, 1.134f, 56, 0.1562f, 4.049f, 0.3f, 1, 0};
    CHECK(IsOnFoot(sprint) && IsSprint(sprint) && !IsSprint(ext) && !IsSprint(intc) && !IsSprint(veh));
    // FOV geral soma ao do preset e nao mexe no resto
    {
        // Entrar varias vezes em carros: o jogo regrava tudo menos o FOV, e o ajuste nao pode acumular.
        Preset gta{1.2f, 5, 0, 0.3f, 0.4f};
        Submode orig = veh, written = Apply(orig, gta);
        for (int i = 0; i < 10; ++i) {
            Submode cur = written;
            cur.dist = 7.25f;
            cur.lookat[1] = 1.25f;
            cur.pitch = 0.16f;
            orig = Recover(cur, written, orig);
            written = Apply(orig, gta);
        }
        CHECK(std::fabs(written.fov - (veh.fov + 5)) < 0.01f);
        CHECK(std::fabs(written.dist - 8.7f) < 0.01f);
        CHECK(std::fabs(written.lookat[1] - 1.55f) < 0.01f);
        CHECK(std::fabs(written.pitch - 0.064f) < 0.001f);
        Submode same = Recover(written, written, orig);
        CHECK(std::memcmp(&same, &orig, sizeof(same)) == 0);
    }
    Preset wide = WithFov(Preset{1.4f, 10, 0, 0}, 15);
    CHECK(wide.fovAdd == 25 && wide.distScale == 1.4f && Apply(ext, wide).fov == 83);
    CHECK(std::memcmp(&ext, [&] { static Submode s; s = Apply(ext, WithFov(Preset{1, 0, 0, 0}, 0)); return &s; }(), 44) == 0);
    // retorno automatico: 0 = do jogo; os outros cabem na janela de comparacao do jogo (900.000.000 ms)
    CHECK(!BlendDone(0.0f) && !BlendDone(0.99f) && BlendDone(1.0f));  // so acerta a camera em uso fora da transicao
    CHECK(ConfigFromIni(ParseIni("")).camera.carSlideCamera);
    CHECK(!ConfigFromIni(ParseIni("[Camera]\nCarSlideCamera=0\n")).camera.carSlideCamera);
    CHECK(car_recenter::HoldMs(0) == 0 && car_recenter::HoldMs(7) == 0 && car_recenter::HoldMs(1) == 10000);
    CHECK(car_recenter::HoldMs(2) > car_recenter::HoldMs(1) && car_recenter::HoldMs(2) < 900000000);
    // bloco ativo: [atual][de][para][posicao], com a lista antes
    {
        uint8_t mem[44 * 8 + 64] = {};
        Submode cur = veh;
        cur.lookat[0] = -1.6f;
        std::memcpy(mem + 8, &ext, 44);         // lista (2 registros) em 8..96
        std::memcpy(mem + 52, &intc, 44);
        std::memcpy(mem + 200, &cur, 44);       // bloco em 200
        std::memcpy(mem + 244, &veh, 44);
        std::memcpy(mem + 288, &veh, 44);
        const float pos[3] = {120.9f, -2.2f, 178.0f};
        std::memcpy(mem + 332, pos, 12);
        int hits = 0;
        CHECK(FindActiveBlock(mem, sizeof(mem), 8, 96, &hits) == 200 && hits == 1);
        static_assert(kBlockPosOffset == 132, "bloco");
        Submode other = veh;
        other.fov = 60;
        std::memcpy(mem + 288, &other, 44);  // em transicao: nao acha
        CHECK(FindActiveBlock(mem, sizeof(mem), 8, 96, &hits) == SIZE_MAX && hits == 0);
    }
    CHECK(ShakeAmplitude(20, 25, 47, 0.05f) == 0 && ShakeAmplitude(50, 25, 47, 0.05f) == 0.05f);
    CHECK(ShakeAmplitude(36, 25, 47, 0.05f) > 0 && ShakeAmplitude(36, 25, 47, 0.05f) < 0.05f);
    for (double tt = 0; tt < 2; tt += 0.013) {
        float sx = 0, sy = 0;
        ShakeOffset(tt, 0.05f, &sx, &sy);
        CHECK(std::fabs(sx) <= 0.0501f && std::fabs(sy) <= 0.0501f);
    }
}

static void TestPadRules() {
    using namespace pad_rules;
    ComboState st;
    uint16_t f = 0;
    // Back + direita: jogo nao ve nada, atalho dispara uma vez
    CHECK(Process(st, kBack, 0, &f) == 0 && f == 0);
    CHECK(Process(st, kBack | kRight, 10, &f) == 0 && f == kRight);
    CHECK(Process(st, kBack | kRight, 20, &f) == 0 && f == 0);
    // solta Back com a direita ainda segurada: direita continua escondida, sem toque de Back
    CHECK(Process(st, kRight, 30, &f) == 0 && f == 0);
    CHECK(Process(st, 0, 40, &f) == 0);
    CHECK(Process(st, kRight, 50, &f) == kRight);  // novo aperto normal chega ao jogo
    CHECK(Process(st, 0, 60, &f) == 0);
    // Back sozinho: escondido enquanto segurado, toque devolvido ao soltar
    CHECK(Process(st, kBack | 0x1000, 100, &f) == 0x1000);  // A continua passando
    CHECK(Process(st, 0, 200, &f) == kBack);
    CHECK(Process(st, 0, 200 + kBackPulseMs - 1, &f) == kBack);
    CHECK(Process(st, 0, 200 + kBackPulseMs, &f) == 0);
    CHECK(Process(st, kUp, 400, &f) == kUp && f == 0);
    CHECK(pad_shortcuts::ParseAction("carcamera") == pad_shortcuts::kCarCamera &&
          pad_shortcuts::ParseAction("none") == pad_shortcuts::kNone && pad_shortcuts::ParseAction("x") == -1);
}

static void TestPadWins() {
    {  // nucleo de patch: assinatura unica, sobreposicao, hex e identificacao do exe
        using namespace patch_rules;
        const uint8_t data[] = {0x90, 0x6A, 0x1E, 0xFF, 0x15, 0x11, 0x22, 0x6A, 0x1E, 0xFF, 0x15, 0x33};
        const uint8_t pat[] = {0x6A, 0x1E, 0xFF, 0x15, 0x00};
        int hits = 0;
        CHECK(FindAll(data, sizeof(data), pat, "xxxx?", 5, &hits) == 7 && hits == 2);  // ambigua: 2 ocorrencias
        const uint8_t pat2[] = {0x15, 0x11};
        hits = 0;
        CHECK(FindAll(data, sizeof(data), pat2, "xx", 2, &hits) == 4 && hits == 1);
        hits = 0;
        CHECK(FindAll(data, sizeof(data), pat2, "xx", 2, &hits) != sizeof(data));
        const uint8_t pat3[] = {0xCC};
        hits = 0;
        CHECK(FindAll(data, sizeof(data), pat3, "x", 1, &hits) == sizeof(data) && hits == 0);
        CHECK(Overlaps(0x1000, 6, 0x1005, 4) && !Overlaps(0x1000, 6, 0x1006, 4) && Overlaps(0x1002, 1, 0x1000, 6));
        char hex[16];
        Hex(data, 3, hex, sizeof(hex));
        CHECK(std::strcmp(hex, "90 6A 1E") == 0);
        Hex(data, 12, hex, sizeof(hex));
        CHECK(std::strlen(hex) < sizeof(hex) && std::strstr(hex, "...") != nullptr);
        CHECK(IdentifyExe("e20156a08ace802e16ae437db52cdf0870649804f36de543fbca83bf8579cfe8", kBuildStamp) == Exe::Steam);
        CHECK(IdentifyExe("91890deda8c6169b20697fc1a174a1f30347e5e96ed91baaf4e221c8cac1a8e8", kBuildStamp) == Exe::Gog);
        CHECK(IdentifyExe("91890DEDA8C6169B20697FC1A174A1F30347E5E96ED91BAAF4E221C8CAC1A8E8", kBuildStamp) == Exe::Gog);
        CHECK(IdentifyExe("00", kBuildStamp) == Exe::SameBuildModified);
        CHECK(IdentifyExe("00", 0x12345678) == Exe::Unknown && IdentifyExe(nullptr, 0) == Exe::Unknown);
    }

    {
        using prompt_rules::MenuPadImage;
        CHECK(MenuPadImage("ui_ctrl_PC_btn_enter") == nullptr);  // sem icone de A no PC
        CHECK(std::strcmp(MenuPadImage("ui_ctrl_PC_key_esc"), "ui_ctrl_360_btn_b") == 0);
        CHECK(std::strcmp(prompt_rules::MenuKeyboardImage("ui_ctrl_360_btn_a"), "ui_ctrl_PC_key_enter") == 0);
        CHECK(std::strcmp(prompt_rules::MenuKeyboardImage("UI_CTRL_360_BTN_X"), "ui_ctrl_PC_key_enter") == 0);
        CHECK(prompt_rules::MenuKeyboardImage("ui_ctrl_360_btn_b") == nullptr);
        CHECK(prompt_rules::MenuKeyboardImage("ui_ctrl_360_btn_ab") == nullptr);
        CHECK(std::strcmp(MenuPadImage("UI_CTRL_PC_KEY_CTRL"), "ui_ctrl_360_btn_lt") == 0);
        CHECK(MenuPadImage("ui_ctrl_PC_key_escx") == nullptr);
        CHECK(MenuPadImage("ui_ctrl_PC_key_r") == nullptr);
        CHECK(MenuPadImage("ui_ctrl_360_btn_a") == nullptr);
        CHECK(MenuPadImage(nullptr) == nullptr);
    }
    using prompt_rules::PadWins;
    CHECK(!PadWins(0, 500, 1000));          // controle nunca usado
    CHECK(PadWins(10000, 9000, 1000));      // controle depois do teclado
    CHECK(PadWins(10000, 10150, 1000));     // entrada fantasma logo depois do controle: continua controle
    CHECK(!PadWins(10000, 11500, 1000));    // teclado de verdade depois: volta para teclas
}

static void TestPadFor() {
    using namespace prompt_rules;
    // {tecla, botao}: 0 R so teclado, 1 R com A, 2 Enter so teclado, 3 E com Y
    const int32_t table[] = {0x13, -1, 0x13, 0, 0x1C, -1, 0x12, 3};
    int sib = -1;
    CHECK(PadFor(table, 4, 3, &sib) == 3 && sib == 3);
    CHECK(PadFor(table, 4, 0, &sib) == 0 && sib == 1);
    CHECK(PadFor(table, 4, 2, &sib) == -1);
    CHECK(PadFor(table, 4, 9, &sib) == -1);
    int over[32];
    CHECK(ParseOverrides("14:B", over, 32) == 1 && over[14] == 1 && over[13] == -1);
    CHECK(ParseOverrides(" 14:b, 19:DD;3:Start ", over, 32) == 3 && over[19] == 19 && over[3] == 7);
    CHECK(ParseOverrides("", over, 32) == 0 && over[14] == -1);
    CHECK(ParseOverrides("14:Z", over, 32) == -1);
    CHECK(ParseOverrides("x:B", over, 32) == -1);
    CHECK(ParseOverrides("40:B", over, 32) == -1);
}

static void TestKbmRules() {
    using namespace kbm_rules;
    uint8_t prev[256] = {}, cur[256] = {};
    CHECK(KeyPressed(prev, cur, 256) == -1);
    cur[0x11] = 0x80;
    CHECK(KeyPressed(prev, cur, 256) == 0x11);
    CHECK(KeyPressed(prev, cur, 256) == -1);  // segurada (ou presa): nao conta de novo
    cur[0x11] = 0;
    CHECK(KeyPressed(prev, cur, 256) == -1);
    MouseTravel m;
    uint8_t st[20] = {};
    int32_t jitter = 3;
    std::memcpy(st, &jitter, 4);
    uint32_t t = 1000;
    for (int i = 0; i < 20; ++i, t += 500) CHECK(MouseState(m, st, 16, t) == nullptr);  // ruido espalhado
    int32_t big = 25;
    std::memcpy(st, &big, 4);
    CHECK(MouseState(m, st, 16, t) == nullptr);
    CHECK(MouseState(m, st, 16, t + 16) != nullptr);  // 50 contagens em 16 ms
    uint8_t b[20] = {};
    b[12] = 0x80;
    CHECK(MouseState(m, b, 16, t + 2000) != nullptr);
    CHECK(MouseState(m, b, 16, t + 2016) == nullptr);  // botao segurado
    CHECK(KeyboardEvent(0x1E, 0x80));
    CHECK(!KeyboardEvent(0x1E, 0x00));
    MouseTravel m2;
    CHECK(MouseEvent(m2, 0, 30, 0) == nullptr);
    CHECK(MouseEvent(m2, 4, static_cast<uint32_t>(-15), 10) != nullptr);
    CHECK(MouseEvent(m2, 8, 120, 20) != nullptr);
    CHECK(MouseEvent(m2, 12, 0x80, 30) != nullptr);
    CHECK(MouseEvent(m2, 12, 0, 40) == nullptr);
}

static void TestPoolRules() {
    using namespace pool_rules;
    // getters vistos no jogo
    const uint8_t total[] = {0x8B, 0x41, 0x3C, 0xC3};
    const uint8_t freeB[] = {0x8B, 0x41, 0x4C, 0x8B, 0x49, 0x44, 0x2B, 0xC1, 0xC3};
    const uint8_t page[] = {0x8B, 0x51, 0x44, 0x8B, 0x41, 0x50, 0x2B, 0xC2, 0x0F, 0xAF, 0x41, 0x4C, 0xC3};
    const uint8_t call[] = {0x56, 0x8B, 0xF1, 0x8B, 0x06, 0xFF, 0xD2, 0xC3};
    const uint8_t retOnly[] = {0xC3};
    CHECK(IsSimpleGetter(total) && IsSimpleGetter(freeB) && IsSimpleGetter(page));
    CHECK(!IsSimpleGetter(call) && !IsSimpleGetter(retOnly));
    char good[40] = "chunk0 gpu", bad[40] = {'a', 'b', 1, 0};
    char full[40];
    std::memset(full, 'a', sizeof(full));
    CHECK(ValidName(good) && !ValidName(bad) && !ValidName(full) && !ValidName(""));
    uint32_t mem[12] = {7, 0, 0, 0, 0, 0, 0x00ED3F28, 0, 0, 0, 0, 0};  // COL em [5]: sig 0, off 0, cd 0, td
    mem[5] = 0;
    CHECK(FindCol(reinterpret_cast<const uint8_t*>(mem), sizeof(mem), 0x00ED3F28) == 12);
    CHECK(FindCol(reinterpret_cast<const uint8_t*>(mem), sizeof(mem), 0x12345678) == SIZE_MAX);
    CHECK(Percent(50, 100) == 50 && Percent(0, 0) == 0 && Percent(200, 100) == 100);
    // "push texto / call funcao": base 0x1000, push em 0x1002, call rel32 -> 0x2000
    uint8_t code[32] = {0x90, 0x90, 0x68, 0x78, 0x56, 0x34, 0x12, 0xE8};
    int32_t rel = 0x2000 - (0x1002 + 10);
    std::memcpy(code + 8, &rel, 4);
    uint32_t target = 0;
    CHECK(CallAfterPush(code, sizeof(code), 0x1000, 0x12345678, &target) == 1);
    CHECK(target == 0x2000);
    CHECK(CallAfterPush(code, sizeof(code), 0x1000, 0x11111111, &target) == 0);
    // segunda referencia chamando outra funcao: desencontrado -> 0
    code[16] = 0x68;
    std::memcpy(code + 17, code + 3, 4);
    code[21] = 0xE8;
    int32_t rel2 = 0x3000 - (0x1010 + 10);
    std::memcpy(code + 22, &rel2, 4);
    CHECK(CallAfterPush(code, sizeof(code), 0x1000, 0x12345678, &target) == 0);
    const uint8_t crt[] = {0x6A, 0x0C, 0x68, 0x70, 0xC2, 0xE7, 0x00, 0xE8};
    const uint8_t err[] = {0x8B, 0x4C, 0x24, 0x04, 0x8D, 0x44, 0x24, 0x08, 0x50};
    const uint8_t other[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10, 0x90, 0x90, 0x90};
    CHECK(PrologueLen(crt) == 7);
    CHECK(PrologueLen(err) == 8);
    CHECK(PrologueLen(other) == 0);
    CHECK(IsPoolMessage("Mempool %s is out of memory allocating %d bytes"));
    CHECK(IsPoolMessage("Mempool \"%s\" not large enough!"));
    CHECK(!IsPoolMessage("Loading %s\n"));
}

static void TestLooseRules() {
    using namespace sr2fix::loose_rules;
    CHECK(Key("Credits.XTBL") == "credits.xtbl");
    CHECK(Key("./shaders/Tex.pso_pc") == "shaders\\tex.pso_pc");
    CHECK(Key(".\\a\\b.txt") == "a\\b.txt");
    CHECK(Key("C:\\Users\\x.dat").empty());
    CHECK(Key("\\\\srv\\x").empty());
    CHECK(Key("..\\fora.txt").empty());
    CHECK(Key("").empty());
    CHECK(Key(nullptr).empty());
    CHECK(BaseName("anims\\x.anim_pc") == "x.anim_pc");
    CHECK(BaseName("x.anim_pc") == "x.anim_pc");
    const uint8_t code[] = {0x83, 0xEC, 0x08, 0x12, 0x34};
    const uint8_t pat[] = {0x83, 0xEC, 0x00, 0x12};
    CHECK(MatchAt(code, pat, "xx?x", 4));
    CHECK(!MatchAt(code, pat, "xxxx", 4));
}

static void TestSimStats() {
    using namespace sim_stats_math;
    const float q = 1.0f / 60.0f;
    CHECK(QuantaBin(q, q) == 1);
    CHECK(QuantaBin(2 * q, q) == 2);
    CHECK(QuantaBin(0.0f, q) == 0);
    CHECK(QuantaBin(0.25f, q) == 4);  // 15 quanta -> "4 ou mais"
    CHECK(QuantaBin(q, 0.0f) == 0);
    CHECK(IsExactMultiple(q, q));
    CHECK(IsExactMultiple(3 * q, q));
    CHECK(!IsExactMultiple(0.0105f, q));  // 10,5 ms: dt medido sem arredondar
    CHECK(!IsExactMultiple(0.0f, q));
    CHECK(Advanced(10u, 12u) == 2u);
    CHECK(Advanced(0xFFFFFFFFu, 1u) == 2u);  // contador dando a volta
    Window w;
    w.AddPresent(0, q, q, q, 0.0f);          // Present sem quadro novo
    w.AddPresent(1, q, q, q, 0.5f * q);      // 1 quadro, 1 passo
    w.AddPresent(2, 2 * q, q, 2 * q, 0.0f);  // 2 quadros (1 sem Present), 2 passos
    w.AddPresent(1, 0.008f, q, 0.0f, 0.5f * q);  // dt de 8 ms, nenhum passo
    CHECK(w.presents == 4 && w.presentsNoNewFrame == 1);
    CHECK(w.gameFrames == 4 && w.framesUnseen == 1 && w.sampled == 3);
    CHECK(w.dtBin[0] == 1 && w.dtBin[1] == 1 && w.dtBin[2] == 1);  // 8 ms = 0,48 quantum
    CHECK(w.stepBin[0] == 1 && w.stepBin[1] == 1 && w.stepBin[2] == 1);
    CHECK(w.exact == 2);
    CHECK(w.accSum > 0.99 && w.accSum < 1.01);
    CHECK(Pct(1, 4) == 25.0 && Pct(1, 0) == 0.0);
    w.Reset();
    CHECK(w.presents == 0 && w.dtBin[1] == 0);
    // SimStats=0 (padrao)
    Config def = ConfigFromIni(ParseIni(""));
    CHECK(!def.simStatsEnabled && def.simStatsIntervalSec == 30);
    Config on = ConfigFromIni(ParseIni("[Diagnostics]\nSimStats=1\nSimStatsInterval=10\n"));
    CHECK(on.simStatsEnabled && on.simStatsIntervalSec == 10);
    CHECK(def.animNaNGuard);  // correcao de crash: ligada mesmo sem a chave
    CHECK(def.lodToggleKey == 0x76 && def.lodToggleKey != def.colorToggleKey && def.lodToggleKey != def.drawToggleKey);  // F7, sem conflito
    CHECK(def.shadowMapSize == 0);  // Auto por padrao
    CHECK(!def.shadowSoft && def.shadowSoftTaps == 12 && def.shadowSoftToggleKey == 0x75);
    CHECK(def.shadowSoftToggleKey != def.lodToggleKey && def.shadowSoftToggleKey != def.colorToggleKey &&
          def.shadowSoftToggleKey != def.drawToggleKey);
    {
        Config s = ConfigFromIni(ParseIni("[Shadows]\nSoft=1\nSoftTaps=16\nSoftRadius=2.5\nSoftNoise=0\nSoftToggleKey=F5\n"));
        CHECK(s.shadowSoft && s.shadowSoftTaps == 16 && s.shadowSoftRadius == 2.5f && !s.shadowSoftNoise &&
              s.shadowSoftToggleKey == 0x74);
        CHECK(ConfigFromIni(ParseIni("[Shadows]\nSoftRadius=9\n")).shadowSoftRadius == 1.5f);  // fora da faixa
        CHECK(shadow_soft::NormalizeTaps(16) == 16 && shadow_soft::NormalizeTaps(8) == 8 &&
              shadow_soft::NormalizeTaps(10) == 12);
        // bytecode sintetico ps_3_0: versao, comentario de 2 dwords, mov (2 operandos), fim
        const uint32_t fn[] = {0xFFFF0300u, 0x0002FFFEu, 0x11111111u, 0x22222222u, 0x02000001u, 0x800F0800u,
                               0xA0E40000u, 0x0000FFFFu};
        CHECK(shadow_soft::ShaderBytes(fn) == sizeof(fn));
        CHECK(!shadow_soft::IsGameIntzCombiner(fn));  // tamanho diferente do combinador do jogo
        CHECK(shadow_soft::Fnv1a64(reinterpret_cast<const uint8_t*>("a"), 1) == 0xaf63dc4c8601ec8cull);
    }
    CHECK(ConfigFromIni(ParseIni("[Shadows]\nMapSize=Auto\n")).shadowMapSize == 0);
    CHECK(ConfigFromIni(ParseIni("[Shadows]\nMapSize=2048\n")).shadowMapSize == 2048);
    CHECK(AutoShadowMapSize(0, 4095) == 4096 && AutoShadowMapSize(0, 2047) == 2048);
    CHECK(AutoShadowMapSize(960, 4095) == 960 && AutoShadowMapSize(4096, 2047) == 4096);  // numero no ini vence
    {  // [Night] noites (item 4)
        Config d = ConfigFromIni(ParseIni(""));
        CHECK(!d.nightTables && !d.nightGrade && d.nightSky == 0.0f && d.nightBloom == 1.0f && d.nightGlares == 1.0f);
        Config n = ConfigFromIni(ParseIni("[Night]\nTables=1\nSky=0.5\nBloom=1.7\nGlares=1.3\nShadowDistance=125\n"
                                          "Grade=1\nGradeStrength=0.8\nGradeTint=0.2,0.3,0.9\nGradeCrush=2\n"));
        CHECK(n.nightTables && n.nightGrade && n.nightSky == 0.5f && n.nightGradeStrength == 0.8f);
        CHECK(n.nightGradeTint[2] == 0.9f && n.nightGradeCrush == 0.25f);  // fora da faixa -> padrao
        CHECK(night::Stamp(n.nightSky, n.nightBloom, n.nightGlares, n.nightShadowDistance) ==
              "Sky=0.5;Bloom=1.7;Glares=1.3;ShadowDistance=125");
        CHECK(night::Stamp(0, 1, 1, 0) == "Sky=0;Bloom=1;Glares=1;ShadowDistance=0");
        CHECK(night::Num(0.125f) == "0.125" && night::Num(2.0f) == "2");
        CHECK(night::Weight(12, 0) == 0.0f && night::Weight(23, 0) == 1.0f && night::Weight(3, 30) == 1.0f);
        CHECK(night::Weight(20, 0) == 0.5f && night::Weight(6, 0) == 0.5f);  // meio das rampas
        CHECK(night::Weight(19, 0) == 0.0f && night::Weight(7, 0) == 0.0f && night::Weight(21, 0) == 1.0f);
        CHECK(night::Weight(24, 0) == 0.0f && night::Weight(-1, 0) == 0.0f);
        // relogio: mesmos bytes do exe GOG em 0xA45595
        uint8_t code[40] = {0x90, 0x0F, 0xB6, 0x0D, 0x2C, 0xE7, 0x40, 0x01, 0x0F, 0xB6, 0x15, 0x2D, 0xE7, 0x40, 0x01,
                            0x2B, 0xF1, 0x2B, 0xC2, 0x85, 0xF6, 0x7C, 0x08, 0x75, 0x09, 0x85, 0xC0, 0x7D, 0x05, 0x83,
                            0xC6, 0x18};
        int hits = 0;
        CHECK(night::FindClock(code, sizeof(code), &hits) == 0x0140E72Cu && hits == 1);
        code[11] = 0x2E;  // minuto longe da hora: recusa
        CHECK(night::FindClock(code, sizeof(code), &hits) == 0 && hits == 0);
        code[11] = 0x2D;
        code[30] = 0x19;  // +25 em vez de +24: outro codigo
        CHECK(night::FindClock(code, sizeof(code), &hits) == 0);
    }
    {  // [PostFX] e [Cutscene]: padrao = jogo original
        Config d = ConfigFromIni(ParseIni(""));
        CHECK(d.postFx.blur && d.postFx.bloomStrength == 100 && d.postFx.letterbox);
        Config n = ConfigFromIni(ParseIni("[PostFX]\nBlur=0\nBloomStrength=50\n[Cutscene]\nLetterbox=0\n"));
        CHECK(!n.postFx.blur && n.postFx.bloomStrength == 50 && !n.postFx.letterbox);
        Config bad = ConfigFromIni(ParseIni("[PostFX]\nBloomStrength=150\n"));
        CHECK(bad.postFx.bloomStrength == 100 && bad.warnings.size() == 1);
        std::vector<uint32_t> fake(post_fx::kCompositeBytes / 4, 0);  // tamanho certo, conteudo outro: recusa
        fake[0] = 0xFFFF0300u;
        fake.back() = 0x0000FFFFu;
        CHECK(!post_fx::IsGameComposite(fake.data()) && !post_fx::IsGameComposite(nullptr));
    }
    {  // [HUD] fontes nitidas
        Config d = ConfigFromIni(ParseIni(""));
        CHECK(!d.hudSharpFonts && !d.hudFontDiag && d.hudFontScale == 0 && d.hudFontToggleKey == 0x74);
        Config h = ConfigFromIni(ParseIni("[HUD]\nSharpFonts=1\nFontScale=4\nFontDiag=1\nFontToggleKey=F4\n"));
        CHECK(h.hudSharpFonts && h.hudFontDiag && h.hudFontScale == 4 && h.hudFontToggleKey == 0x73);
        CHECK(ConfigFromIni(ParseIni("[HUD]\nFontScale=Auto\n")).hudFontScale == 0);
        CHECK(ConfigFromIni(ParseIni("[HUD]\nFontScale=3\n")).hudFontScale == 0);  // so 2 ou 4
        CHECK(font_hd::AutoScale(0, 1440, 4095) == 2 && font_hd::AutoScale(0, 2160, 4095) == 4);
        CHECK(font_hd::AutoScale(0, 2160, 2047) == 2 && font_hd::AutoScale(4, 1440, 2047) == 4);
        font_hd::FileHeader fh = {{'S', '2', 'F', 'T'}, 1, 0x1234, {'D', 'X', 'T', '3'}, 512, 512, 4, 2048, 2048, 3};
        uint64_t sz = 44 + 2048ull * 2048 + 1024ull * 1024 + 512ull * 512;
        CHECK(font_hd::ValidHeader(fh, sz));
        CHECK(!font_hd::ValidHeader(fh, sz - 1));  // arquivo cortado
        fh.scale = 3;
        CHECK(!font_hd::ValidHeader(fh, sz));
        fh.scale = 4;
        fh.srcFourCC[3] = '1';
        CHECK(!font_hd::ValidHeader(fh, sz));  // DXT1 nao e fonte
        CHECK(font_hd::DxtLevelBytes(512, 256) == 131072 && font_hd::DxtLevelBytes(2, 2) == 16);
    }
    CHECK(!ConfigFromIni(ParseIni("[Stability]\nAnimNaNGuard=0\n")).animNaNGuard);
}

static void TestMemTrack() {
    using namespace mem_track_rules;
    uint8_t pat[16];
    char mask[17];
    CHECK(ParseAob("6A FF 68 ?? ?? 00", pat, mask, sizeof(pat)) == 6);
    CHECK(pat[0] == 0x6A && pat[1] == 0xFF && pat[2] == 0x68 && pat[5] == 0x00);
    CHECK(std::strcmp(mask, "xxx??x") == 0);
    CHECK(ParseAob("6A F", pat, mask, sizeof(pat)) == 0);          // byte incompleto
    CHECK(ParseAob("6A GG", pat, mask, sizeof(pat)) == 0);         // hex invalido
    CHECK(ParseAob("00 00 00 00", pat, mask, 3) == 0);             // nao cabe
    static PoolStat table[16];
    bool added = false;
    void* a = reinterpret_cast<void*>(0x01000000);
    CHECK(FindOrAdd(table, 16, a, false) == nullptr);              // sem criar: ausente
    PoolStat* s = FindOrAdd(table, 16, a, true, &added);
    CHECK(s && added && s->key == a);
    CHECK(FindOrAdd(table, 16, a, true, &added) == s && !added);   // segunda vez: o mesmo slot
    for (uintptr_t i = 1; i < 16; ++i) CHECK(FindOrAdd(table, 16, reinterpret_cast<void*>(0x01000000 + i * 0x80), true));
    CHECK(FindOrAdd(table, 16, reinterpret_cast<void*>(0x02000000), true) == nullptr);  // cheia
    CHECK(FindOrAdd(table, 16, nullptr, true) == nullptr);
    CHECK(PlausibleRow(0x10, 0x10, true, 100, 50, 40));
    CHECK(!PlausibleRow(0x11, 0x10, true, 100, 50, 40));   // vtable trocou: objeto reusado
    CHECK(!PlausibleRow(0x10, 0x10, false, 100, 50, 40));  // nome ilegivel
    CHECK(!PlausibleRow(0x10, 0x10, true, 100, 150, 40));  // commit acima da reserva
    CHECK(!PlausibleRow(0x10, 0x10, true, 100, 50, 140));  // uso acima da reserva
    CHECK(!IsLate(500000, 0));       // fase 2 ainda nao comecou
    CHECK(!IsLate(1000, 2000) && IsLate(2000, 2000));
    char line[256];
    CsvPoolRow(line, sizeof(line), 60, "a,\"b", 0x1234, kVirtual, 10, 8, 4, 2, 3, 100, 0, 1);
    CHECK(std::strcmp(line, "60,pool,\"a__b\",0x00001234,virtual,10,8,4,2,3,100,0,1,,,,,\n") == 0);
    CsvProcRow(line, sizeof(line), 5, 1, 2, 3, 4, 5);
    CHECK(std::strcmp(line, "5,proc,,,,,,,,,,,,1,2,3,4,5\n") == 0);
    // Colunas iguais ao cabecalho.
    auto commas = [](const char* t) { int n = 0; for (; *t; ++t) n += *t == ','; return n; };
    CHECK(commas(CsvHeader()) == commas(line));
    // MemTrack=0 (padrao): nada instalado.
    Config c = ConfigFromIni(ParseIni(""));
    CHECK(!c.memTrackEnabled && c.memTrackIntervalSec == 60);
    Config on = ConfigFromIni(ParseIni("[Diagnostics]\nMemTrack=1\nMemTrackInterval=5\n"));
    CHECK(on.memTrackEnabled && on.memTrackIntervalSec == 60 && !on.warnings.empty());  // 5 fora de 10..3600
    mem_track::Configure(false, 60, L".");
    mem_track::InstallHooks();
    mem_track::Start();
    CHECK(!mem_track::Enabled() && mem_track::HooksInstalled() == 0);
}

static void TestIniEdit() {
    using sr2fix::ini_edit::SetKey;
    const std::string base = "; topo\r\n[Shadows]\r\n; comentario\r\nSoft=1\r\nSoftTaps=16\r\n\r\n[HUD]\r\nSharpFonts=1\r\n";
    // troca so o valor, mantem comentarios, ordem e \r\n
    CHECK(SetKey(base, "shadows", "soft", "0") ==
          "; topo\r\n[Shadows]\r\n; comentario\r\nSoft=0\r\nSoftTaps=16\r\n\r\n[HUD]\r\nSharpFonts=1\r\n");
    // chave nova entra no fim da secao (antes da linha vazia)
    CHECK(SetKey(base, "Shadows", "SoftRadius", "2") ==
          "; topo\r\n[Shadows]\r\n; comentario\r\nSoft=1\r\nSoftTaps=16\r\nSoftRadius=2\r\n\r\n[HUD]\r\nSharpFonts=1\r\n");
    // secao nova no fim
    CHECK(SetKey(base, "Overlay", "Notify", "0") == base + "\r\n[Overlay]\r\nNotify=0\r\n");
    // \n puro, sem \n no fim, chave repetida (todas mudam), comentario com a mesma chave nao conta
    CHECK(SetKey("[A]\n;X=9\nX=1\nX=2", "a", "x", "3") == "[A]\n;X=9\nX=3\nX=3");
    // mesma chave em outra secao nao muda
    CHECK(SetKey("[A]\nK=1\n[B]\nK=1\n", "B", "K", "5") == "[A]\nK=1\n[B]\nK=5\n");
    // indentacao preservada e espacos em volta do = normalizados
    CHECK(SetKey("[A]\n  K = 1\n", "A", "K", "2") == "[A]\n  K=2\n");
    // arquivo vazio
    CHECK(SetKey("", "A", "K", "1") == "[A]\r\nK=1\r\n");
    // o resultado le de volta com o leitor do fix
    IniData ini = ParseIni(SetKey(base, "HUD", "SharpFonts", "0"));
    CHECK(ini["hud"]["sharpfonts"] == "0");
    CHECK(ini["shadows"]["softtaps"] == "16");
}

static void TestOverlayMenu() {
    using namespace sr2fix::overlay_menu;
    std::vector<Item> items = {
        {"P1", "Bool", "S", "B", Kind::Bool, "0", nullptr, 0, 0, 0, Live::Now},
        {"P1", "Lista", "S", "C", Kind::Choice, "12", "8|12|16", 0, 0, 0, Live::Now},
        {"P1", "Num", "S", "R", Kind::Range, "1.5", nullptr, 0.5f, 4.0f, 0.25f, Live::Restart},
        {"P2", "Rotulos", "T", "Corner", Kind::Choice, "TopLeft", "TopLeft:sup esq|TopRight:sup dir", 0, 0, 0, Live::Now},
    };
    CHECK(Pages(items).size() == 2);
    CHECK(Rows(items, 0).size() == 3 && Rows(items, 1).size() == 1 && Rows(items, 2).empty());
    Values v;
    State st;
    // valores padrao e exibicao
    CHECK(Display(items[0], v) == "DESLIGADO");
    CHECK(Display(items[1], v) == "12");
    CHECK(Display(items[2], v) == "1.5");
    CHECK(Display(items[3], v) == "sup esq");
    // A alterna o bool e devolve a mudanca para gravar
    Change c = Apply(st, items, v, kAccept);
    CHECK(c.changed && c.item == &items[0] && c.value == "1" && v["s.b"] == "1" && Display(items[0], v) == "LIGADO");
    c = Apply(st, items, v, kLeft);
    CHECK(c.changed && v["s.b"] == "0");
    // cima no topo vai para o ultimo; baixo volta ao primeiro
    Apply(st, items, v, kUp);
    CHECK(st.row == 2);
    Apply(st, items, v, kDown);
    CHECK(st.row == 0);
    // lista: direita/esquerda param nas pontas; A da a volta
    Apply(st, items, v, kDown);
    c = Apply(st, items, v, kRight);
    CHECK(c.changed && v["s.c"] == "16");
    c = Apply(st, items, v, kRight);
    CHECK(!c.changed && v["s.c"] == "16");
    c = Apply(st, items, v, kAccept);
    CHECK(c.changed && v["s.c"] == "8");
    c = Apply(st, items, v, kLeft);
    CHECK(!c.changed);
    // numero: passos na grade, limites, A nao muda
    Apply(st, items, v, kDown);
    c = Apply(st, items, v, kRight);
    CHECK(c.changed && v["s.r"] == "1.75");
    c = Apply(st, items, v, kAccept);
    CHECK(!c.changed);
    v["s.r"] = "3.9";  // fora da grade: volta para ela
    c = Apply(st, items, v, kRight);
    CHECK(v["s.r"] == "4");
    c = Apply(st, items, v, kRight);
    CHECK(!c.changed && v["s.r"] == "4");
    v["s.r"] = "0.5";
    c = Apply(st, items, v, kLeft);
    CHECK(!c.changed && v["s.r"] == "0.5");
    // valor do ini fora da lista: mostra como esta; mudar leva para a primeira opcao
    v["s.c"] = "10";
    CHECK(Display(items[1], v) == "10");
    CHECK(Step(items[1], v, 1) == "8");
    // bool do ini em outras grafias
    v["s.b"] = "true";
    CHECK(Display(items[0], v) == "LIGADO");
    CHECK(Step(items[0], v, 1) == "0");
    // paginas: RB avanca e volta ao inicio, LB volta; a linha recomeca
    Apply(st, items, v, kNextPage);
    CHECK(st.page == 1 && st.row == 0);
    c = Apply(st, items, v, kRight);
    CHECK(c.changed && v["t.corner"] == "TopRight" && Display(items[3], v) == "sup dir");
    Apply(st, items, v, kNextPage);
    CHECK(st.page == 0);
    Apply(st, items, v, kPrevPage);
    CHECK(st.page == 1);
    // B fecha; estado invalido e corrigido
    c = Apply(st, items, v, kClose);
    CHECK(c.close && !c.changed);
    st.page = 7, st.row = 9;
    Apply(st, items, v, kDown);
    CHECK(st.page == 0 && st.row == 1);
    // numeros iguais em grafias diferentes
    CHECK(SameValue("2", "2.0") && SameValue("Auto", "auto") && !SameValue("2", "2x"));
    CHECK(Fmt(0.25f) == "0.25" && Fmt(2.0f) == "2" && Fmt(1.5f) == "1.5" && Fmt(-0.0f) == "0");
    // sem itens: nada quebra
    std::vector<Item> none;
    CHECK(Apply(st, none, v, kClose).close);
    CHECK(!Apply(st, none, v, kDown).changed);
}

static void TestOverlayConfig() {
    Config d;
    CHECK(d.overlayEnabled && d.overlayNotify && d.overlayKey == 0x73 && d.overlayCorner == 0);
    CHECK(d.pad.down == sr2fix::pad_shortcuts::kOverlay);
    Config c = ConfigFromIni(ParseIni("[Overlay]\nEnabled=0\nNotify=0\nKey=F3\nCorner=BottomRight\nScale=1.5\n[Pad]\nDown=overlay\nUp=painel\n"));
    CHECK(!c.overlayEnabled && !c.overlayNotify && c.overlayKey == VK_F3 && c.overlayCorner == 3 && c.overlayScale == 1.5f);
    CHECK(c.pad.down == sr2fix::pad_shortcuts::kOverlay && c.pad.up == sr2fix::pad_shortcuts::kOverlay);
    Config bad = ConfigFromIni(ParseIni("[Overlay]\nCorner=meio\nScale=9\n"));
    CHECK(bad.overlayCorner == 0 && bad.overlayScale == 1.0f && bad.warnings.size() == 2);
}

static void TestOverlayView() {
    using namespace sr2fix;
    using overlay_draw::RowType;
    const auto& items = overlay_items::Items();
    overlay_menu::Values v;
    v["shadows.soft"] = "1";
    v["shadows.softtaps"] = "16";
    v["shadows.softradius"] = "2";
    v["draw.shadowdistance"] = "250";
    overlay_menu::State st;
    st.page = 1;
    st.row = 2;
    overlay_draw::Panel p = overlay_items::MakeView(items, v, st, [](const overlay_menu::Item& it) {
        return it.live != overlay_menu::Live::Restart;
    });
    CHECK(p.tabs.size() == 6 && p.activeTab == 1);
    CHECK(p.tabs[0] == L"IMAGEM" && p.tabs[1] == L"SOMBRAS E LUZ" && p.tabs[2] == L"C\x00C2MERA");
    CHECK(p.rows.size() == 7);
    CHECK(p.rows[0].type == RowType::Toggle && p.rows[0].on && !p.rows[0].selected && p.rows[0].group == L"SOMBRAS");
    CHECK(p.rows[1].type == RowType::Stepper && p.rows[1].value == L"16" && p.rows[1].group.empty());  // lista
    CHECK(p.rows[2].type == RowType::Slider && p.rows[2].selected && p.rows[2].value == L"2");
    CHECK(std::fabs(p.rows[2].frac - (2.0f - 0.5f) / 3.5f) < 1e-5f);                              // faixa 0,5..4
    CHECK(p.rows[3].type == RowType::Stepper && p.rows[3].value == L"250 m");
    CHECK(p.rows[4].type == RowType::Stepper && p.rows[4].reopen && p.rows[4].value == L"Auto");      // mapa: ao reabrir
    CHECK(p.rows[5].group == L"OCLUS\x00C3O AMBIENTE");
    // todas as paginas cabem no painel sem rolar (40 por linha, 36 por grupo)
    for (int page = 0; page < 6; ++page) {
        overlay_menu::State ps;
        ps.page = page;
        overlay_draw::Panel pp = overlay_items::MakeView(items, v, ps, [](const overlay_menu::Item&) { return true; });
        float h = 0;
        for (const auto& r : pp.rows) h += (r.group.empty() ? 0.0f : 36.0f) + 40.0f;
        CHECK(!pp.rows.empty() && !pp.rows[0].group.empty() && h <= overlay_draw::BodySpace());
    }
    CHECK(!p.rows[0].reopen);
    // ingles: todo texto do painel tem traducao (menos nomes de idioma, valores e numeros) e a vista sai traduzida
    auto hasEn = [](const std::string& t) { return ui_lang::FindEn(t.c_str()) != nullptr; };
    for (const auto& it : items) {
        CHECK(hasEn(it.page) && hasEn(it.label) && (!it.group || hasEn(it.group)));
        for (const auto& c : overlay_menu::Choices(it))
            CHECK(hasEn(c.label) || c.label == c.value || c.label == c.value + " m" || c.value == "pt-BR" || c.value == "en");
    }
    ui_lang::Set(ui_lang::kEn);
    overlay_draw::Panel en = overlay_items::MakeView(items, v, st, [](const overlay_menu::Item&) { return true; });
    CHECK(en.tabs[0] == L"IMAGE" && en.tabs[1] == L"SHADOWS" && en.rows[0].label == L"Soft shadow edges" && en.rows[0].group == L"SHADOWS");
    CHECK(overlay_menu::Display(items[0], v) == "OFF" && std::string(ui_lang::T("sem traducao")) == "sem traducao");
    ui_lang::Set(ui_lang::kPt);
    CHECK(overlay_menu::Display(items[0], v) == "DESLIGADO");
    const LANGID ptPt = MAKELANGID(LANG_PORTUGUESE, SUBLANG_PORTUGUESE), de = MAKELANGID(LANG_GERMAN, SUBLANG_GERMAN);
    CHECK(!ui_lang::Resolve(ui_lang::kAuto, ptPt) && ui_lang::Resolve(ui_lang::kAuto, de));
    CHECK(ui_lang::Resolve(ui_lang::kEn, ptPt) && !ui_lang::Resolve(ui_lang::kPt, de));
    CHECK(ConfigFromIni(ParseIni("")).overlayLanguage == 0 && ConfigFromIni(ParseIni("[Overlay]\nLanguage=en\n")).overlayLanguage == 2);
    CHECK(ConfigFromIni(ParseIni("[Overlay]\nLanguage=pt-BR\n")).overlayLanguage == 1);
    CHECK(ConfigFromIni(ParseIni("[Overlay]\nLanguage=xx\n")).warnings.size() == 1);
    std::wstring label, state;
    overlay_draw::SplitNotice(L"Fontes do HUD: N\x00CDTIDAS", &label, &state);
    CHECK(label == L"Fontes do HUD: " && state == L"N\x00CDTIDAS");
    overlay_draw::SplitNotice(L"Painel: Tamanho: 1.5", &label, &state);
    CHECK(label == L"Painel: Tamanho: " && state == L"1.5");
    overlay_draw::SplitNotice(L"sem estado", &label, &state);
    CHECK(label == L"sem estado" && state.empty());
    CHECK(overlay_draw::Widen("\xE7\xE3o") == L"\x00E7\x00E3o");
}

// AnimNaNGuard, ponto do peso por osso (crash de 16/12 ao entrar no carro): o stub de verdade, com o peso posto na
// mesma comparacao do jogo (fldz; fcom [edi]). Peso > 0 chama a leitura dos ossos; 0, negativo e NaN gravam peso 0.
void TestAnimGuardPerBone() {
    long anim = 0, before = sr2fix::anim_guard::PerBoneHits();
    CHECK(sr2fix::anim_guard::SelfTestPerBone(0.5f, &anim) == 1 && anim == -1);
    CHECK(sr2fix::anim_guard::SelfTestPerBone(1e-30f, &anim) == 1);
    CHECK(sr2fix::anim_guard::SelfTestPerBone(0.0f, &anim) == 0 && anim == -1);
    CHECK(sr2fix::anim_guard::SelfTestPerBone(-1.0f, &anim) == 0 && anim == -1);
    CHECK(sr2fix::anim_guard::PerBoneHits() == before);
    float nan;
    uint32_t bits = 0xFFC00000u;  // o NaN do minidump
    std::memcpy(&nan, &bits, 4);
    CHECK(sr2fix::anim_guard::SelfTestPerBone(nan, &anim) == 0 && anim == 0x83);
    CHECK(sr2fix::anim_guard::PerBoneHits() == before + 1);
    bits = 0x7F800000u;  // +infinito continua "usar", como no jogo
    std::memcpy(&nan, &bits, 4);
    CHECK(sr2fix::anim_guard::SelfTestPerBone(nan, &anim) == 1);
}

// Painel gravando outra chave nao desfaz a tecla; mudar a propria chave vale.
static void TestToggleReload() {
    using sr2fix::toggle_rules::AfterReload;
    CHECK(AfterReload(false, true, true) == false);   // desligado na tecla, ini igual
    CHECK(AfterReload(true, false, false) == true);   // ligado na tecla, ini igual
    CHECK(AfterReload(true, true, false) == false);
    CHECK(AfterReload(false, false, true) == true);
}

static int __cdecl DetourAdd(int a) { return a + 1; }
static void* volatile g_detourOrig = nullptr;
static int __cdecl DetourHook(int a) { return reinterpret_cast<int(__cdecl*)(int)>(g_detourOrig)(a) + 100; }

// Detour de verdade numa funcao montada na memoria (mov eax,[esp+4] / inc eax / nop / ret).
static void TestDetour() {
    using namespace sr2fix;
    const uint8_t code[] = {0x8B, 0x44, 0x24, 0x04, 0x40, 0x90, 0xC3};
    auto* fn = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    std::memcpy(fn, code, sizeof(code));
    auto call = reinterpret_cast<int(__cdecl*)(int)>(fn);
    CHECK(call(1) == DetourAdd(1));
    void* hook = reinterpret_cast<void*>(&DetourHook);
    CHECK(!patch::Detour("Teste", "curto", reinterpret_cast<uintptr_t>(fn), 4, hook, &g_detourOrig));
    CHECK(g_detourOrig == nullptr);
    CHECK(patch::Detour("Teste", "soma", reinterpret_cast<uintptr_t>(fn), 5, hook, &g_detourOrig));
    CHECK(g_detourOrig != nullptr && call(1) == 102);
    void* volatile other = nullptr;
    CHECK(!patch::Detour("Teste", "repetido", reinterpret_cast<uintptr_t>(fn), 5, hook, &other));
    CHECK(other == nullptr && call(1) == 102);
    CHECK(patch::Restore("Teste", "soma") && call(1) == 2);
    VirtualFree(fn, 0, MEM_RELEASE);
}

int main() {
    TestToggleReload();
    TestDetour();
    TestAnimGuardPerBone();
    TestOverlayView();
    TestIniEdit();
    TestOverlayMenu();
    TestOverlayConfig();
    TestLooseRules();
    TestPoolRules();
    TestKbmRules();
    TestPadFor();
    TestPadWins();
    TestPadRules();
    TestCameraRules();
    TestPromptRules();
    TestDebugVars();
    TestColorConfig();
    TestIoRules();
    TestDiag();
    TestMemTrack();
    TestSimStats();
    TestResTable();
    TestPacing();
    TestQpcMath();
    TestMonitorPick();
    TestParseIni();
    TestDefaults();
    TestValuesAndInvalid();
    TestLoadConfigFile();
    TestFormatLine();
    TestLogFile();
    std::printf("%d verificacoes, %d falhas\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
