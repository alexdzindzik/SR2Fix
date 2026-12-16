#include "fixes/overlay.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "core/config.h"
#include "core/log.h"
#include "fixes/color_grade.h"
#include "fixes/font_hd.h"
#include "fixes/frame_limiter.h"
#include "fixes/game_clock.h"
#include "fixes/ini_edit.h"
#include "fixes/overlay_draw.h"
#include "fixes/overlay_items.h"
#include "fixes/overlay_menu.h"
#include "fixes/pad_shortcuts.h"
#include "fixes/ui_lang.h"

namespace sr2fix {
namespace overlay {
namespace {

using overlay_items::Items;
using overlay_menu::Item;
using overlay_menu::Kind;
using overlay_menu::Live;

// Tempos e medidas da tela (em ms ou em fracao da altura da tela).
const DWORD kNoticeMs = 2000;          // quanto um aviso fica na tela
const DWORD kNoticeFadeMs = 400;       // os ultimos ms somem aos poucos
const DWORD kNoticeInMs = 120;         // e os primeiros aparecem aos poucos
const double kPanelFadeMs = 120.0;     // abrir/fechar o painel
const DWORD kStatsEveryMs = 500;       // linha de FPS e hora
const size_t kMaxNotices = 3;
const DWORD kWriteDelayMs = 500;       // grava o ini meio segundo depois da ultima mudanca
const DWORD kIniCheckMs = 1000;        // com o painel aberto, rele o ini se outro programa mudou
const DWORD kRepeatDelayMs = 400;      // segurar uma direcao repete depois disso...
const DWORD kRepeatEveryMs = 120;      // ...a cada tanto
const float kBaseHeight = 720.0f;      // medidas do visual em base 1280x720 (x2 em 1440p, x3 em 4K)

// Botoes do XInput (XINPUT_GAMEPAD_*).
const uint16_t kPadUp = 0x0001, kPadDown = 0x0002, kPadLeft = 0x0004, kPadRight = 0x0008;
const uint16_t kPadBack = 0x0020, kPadLB = 0x0100, kPadRB = 0x0200, kPadA = 0x1000, kPadB = 0x2000, kPadX = 0x4000,
               kPadY = 0x8000;
// Com o painel aberto o jogo nao ve estes (Start e os analogicos continuam com o jogo).
const uint16_t kPadNav =
    kPadUp | kPadDown | kPadLeft | kPadRight | kPadBack | kPadLB | kPadRB | kPadA | kPadB | kPadX | kPadY;

Settings g_s;
std::wstring g_ini;
volatile bool g_open = false;
bool g_failed = false;

// --- avisos ---
struct Notice {
    std::string text;
    DWORD start, until;
    IDirect3DTexture9* tex;  // desenhado na thread do Present na primeira vez
    int w, h;
    float scale;
};
SRWLOCK g_noteLock = SRWLOCK_INIT;
std::deque<Notice> g_notes;

// --- entrada do controle (vem da thread que le o XInput) ---
SRWLOCK g_padLock = SRWLOCK_INIT;
std::vector<overlay_menu::Input> g_padQueue;
uint16_t g_padPrev[4] = {}, g_padHeld[4] = {};
DWORD g_padPressAt[4][16] = {}, g_padRepeatAt[4][16] = {};

// --- painel ---
overlay_menu::State g_state;
overlay_menu::Values g_values;
std::map<std::string, std::pair<const Item*, std::string>> g_pending;  // id -> (item, valor) a gravar
DWORD g_lastChange = 0, g_lastIniCheck = 0;
FILETIME g_iniTime = {};
bool g_backedUp = false;
bool g_dirty = true;  // abas/linhas mudaram: redesenhar
bool g_keyPrev[256] = {};
DWORD g_keyPressAt[256] = {}, g_keyRepeatAt[256] = {};

template <class T>
void SafeRelease(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

bool GameHasFocus() {
    DWORD pid = 0;
    HWND fg = GetForegroundWindow();
    if (fg) GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

// ---------------------------------------------------------------- ini

bool ReadFile(const std::wstring& path, std::string* out) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return false;
    char buf[4096];
    size_t n;
    out->clear();
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out->append(buf, n);
    fclose(f);
    return true;
}

FILETIME IniTime() {
    WIN32_FILE_ATTRIBUTE_DATA a = {};
    if (!GetFileAttributesExW(g_ini.c_str(), GetFileExInfoStandard, &a)) return FILETIME{};
    return a.ftLastWriteTime;
}

// Valores mostrados no painel = ini do disco, com as mudancas ainda nao gravadas por cima.
void LoadValues() {
    std::string text;
    if (!ReadFile(g_ini, &text)) return;
    IniData ini = ParseIni(text);
    g_values.clear();
    for (const auto& sec : ini)
        for (const auto& kv : sec.second) g_values[sec.first + "." + kv.first] = kv.second;
    for (const auto& p : g_pending) g_values[p.first] = p.second.second;  // o que ainda nao foi gravado vence
    g_dirty = true;
    g_iniTime = IniTime();
}

// Grava so as chaves mudadas. Escreve num .tmp e troca o arquivo de uma vez: uma queda no meio nao deixa o ini pela metade.
// A thread que vigia o ini ve a mudanca e aplica no jogo.
bool WritePending() {
    if (g_pending.empty()) return true;
    std::string text;
    if (!ReadFile(g_ini, &text)) {
        LOG_W("[Overlay] Nao consegui ler %ls para gravar", g_ini.c_str());
        return false;
    }
    if (!g_backedUp) {
        g_backedUp = CopyFileW(g_ini.c_str(), (g_ini + L".bak").c_str(), FALSE) != 0;
        if (g_backedUp) LOG_I("[Overlay] Copia do ini antes da primeira mudanca: sr2fix.ini.bak");
    }
    std::string list;
    for (const auto& p : g_pending) {
        text = ini_edit::SetKey(text, p.second.first->section, p.second.first->key, p.second.second);
        list += std::string(list.empty() ? "" : ", ") + p.second.first->section + "." + p.second.first->key + "=" +
                p.second.second;
    }
    std::wstring tmp = g_ini + L".tmp";
    FILE* f = nullptr;
    bool ok = _wfopen_s(&f, tmp.c_str(), L"wb") == 0 && f;
    if (ok) {
        ok = fwrite(text.data(), 1, text.size(), f) == text.size();
        ok = fclose(f) == 0 && ok;
    }
    ok = ok && MoveFileExW(tmp.c_str(), g_ini.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        LOG_W("[Overlay] Falha ao gravar o ini (%s); nada mudou no arquivo", list.c_str());
        Notify(ui_lang::T("Painel: N\xC3O GRAVADO (veja o log)"));
        return false;
    }
    LOG_I("[Overlay] Gravado no ini pelo painel: %s (a releitura do ini aplica)", list.c_str());
    g_pending.clear();
    g_iniTime = IniTime();
    return true;
}

// A opcao vale agora ou so ao reabrir? Algumas dependem de o recurso ter sido ligado quando o jogo abriu.
bool LiveNow(const Item& it) {
    switch (it.live) {
    case Live::Now: return true;
    case Live::Restart: return false;
    case Live::IfColor: return color_grade::Enabled();
    case Live::IfFonts: return font_hd::Live();
    case Live::IfLimiter: return frame_limiter::LimitEnabled();
    }
    return false;
}

// ---------------------------------------------------------------- painel

void SetOpen(bool open) {
    if (open == g_open) return;
    if (open) {
        LoadValues();
        g_dirty = true;
    } else {
        WritePending();
    }
    g_open = open;
    LOG_I("[Overlay] Painel %s", open ? "aberto" : "fechado");
}

int ModeOf(const std::string& v) {
    return ConfigFromIni(ParseIni("[Overlay]\nLanguage=" + v + "\n")).overlayLanguage;
}

// Aplica uma entrada ao menu. A mudanca vai para a fila (g_pending) e e gravada meio segundo depois da ultima.
void HandleInput(overlay_menu::Input in) {
    overlay_menu::Change c = overlay_menu::Apply(g_state, Items(), g_values, in);
    if (c.close) {
        SetOpen(false);
        return;
    }
    g_dirty = true;
    if (!c.changed) return;
    g_pending[overlay_menu::IdOf(*c.item)] = std::make_pair(c.item, c.value);
    g_lastChange = GetTickCount();
    if (overlay_menu::IdOf(*c.item) == "overlay.language") ui_lang::Set(ModeOf(c.value));  // sem esperar a releitura
    Notify("%s: %s%s%s", ui_lang::T(c.item->label), overlay_menu::Display(*c.item, g_values).c_str(),
           LiveNow(*c.item) ? "" : " ", LiveNow(*c.item) ? "" : ui_lang::T("(ao reabrir)"));
}

// Tecla apertada agora (ou repetindo, se repeat). So com o jogo em foco.
bool KeyEdge(int vk, bool repeat, DWORD now) {
    bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    bool fire = false;
    if (down && !g_keyPrev[vk]) {
        fire = true;
        g_keyPressAt[vk] = g_keyRepeatAt[vk] = now;
    } else if (down && repeat && now - g_keyPressAt[vk] >= kRepeatDelayMs && now - g_keyRepeatAt[vk] >= kRepeatEveryMs) {
        fire = true;
        g_keyRepeatAt[vk] = now;
    }
    g_keyPrev[vk] = down;
    return fire;
}

// Uma vez por quadro, na thread do Present: abre/fecha, consome a fila do controle, le o teclado e grava o pendente.
void PollInput() {
    DWORD now = GetTickCount();
    bool focus = GameHasFocus();
    if (!focus && g_open) SetOpen(false);  // Alt+Tab fecha o painel
    bool toggle = pad_shortcuts::Take(pad_shortcuts::kOverlay);
    if (focus && g_s.key && KeyEdge(g_s.key, false, now)) toggle = true;
    if (toggle) SetOpen(!g_open);

    std::vector<overlay_menu::Input> pad;
    AcquireSRWLockExclusive(&g_padLock);
    pad.swap(g_padQueue);
    ReleaseSRWLockExclusive(&g_padLock);
    if (!g_open) return;
    for (overlay_menu::Input in : pad) {
        if (!g_open) break;
        HandleInput(in);
    }
    if (focus && g_open) {
        struct K {
            int vk;
            overlay_menu::Input in;
            bool repeat;
        };
        static const K keys[] = {{VK_UP, overlay_menu::kUp, true},       {VK_DOWN, overlay_menu::kDown, true},
                                 {VK_LEFT, overlay_menu::kLeft, true},   {VK_RIGHT, overlay_menu::kRight, true},
                                 {VK_RETURN, overlay_menu::kAccept, false}, {VK_ESCAPE, overlay_menu::kClose, false},
                                 {VK_PRIOR, overlay_menu::kPrevPage, false}, {VK_NEXT, overlay_menu::kNextPage, false},
                                 {VK_TAB, overlay_menu::kNextPage, false}};
        for (const K& k : keys)
            if (KeyEdge(k.vk, k.repeat, now) && g_open) HandleInput(k.in);
    }
    if (!g_pending.empty() && now - g_lastChange >= kWriteDelayMs) WritePending();
    if (g_open && g_pending.empty() && now - g_lastIniCheck >= kIniCheckMs) {
        g_lastIniCheck = now;
        FILETIME t = IniTime();
        if (CompareFileTime(&t, &g_iniTime) != 0) LoadValues();  // ini mudado a mao com o painel aberto
    }
}

// ---------------------------------------------------------------- desenho
// O visual (overlay_draw, GDI+) vira texturas MANAGED do tamanho exato em pixels; aqui so se desenham quadrados com
// elas, alfa pre-multiplicado, amostragem por ponto (1 texel = 1 pixel). Camadas: fundo fixo (muda com o tamanho
// da tela), abas e linhas (mudam com a entrada), FPS e hora (2x por segundo) e um aviso por textura.

struct Tex {
    IDirect3DTexture9* t = nullptr;
    int w = 0, h = 0;
};

IDirect3DDevice9* g_dev = nullptr;
IDirect3DStateBlock9* g_sb = nullptr;
Tex g_bg, g_content, g_stats;
float g_bgScale = 0;      // escala com que o fundo foi desenhado
bool g_bgEnglish = false;  // e o idioma
DWORD g_statsAt = 0;
double g_anim = 0;        // 0 = painel fechado, 1 = aberto (fade)
bool g_drawInit = false;
struct Vtx {
    float x, y, z, rhw;
    DWORD c;
    float u, v;
};
const DWORD kFvf = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;
LARGE_INTEGER g_freq = {}, g_lastFrame = {};
double g_frameMs = 0.0, g_dtMs = 0.0;

void ReleaseTex(Tex& t) {
    SafeRelease(t.t);
    t.w = t.h = 0;
}

void ReleaseNotices() {
    AcquireSRWLockExclusive(&g_noteLock);
    for (Notice& n : g_notes) SafeRelease(n.tex);
    ReleaseSRWLockExclusive(&g_noteLock);
}

void ReleaseAll() {
    SafeRelease(g_sb);
    ReleaseTex(g_bg);
    ReleaseTex(g_content);
    ReleaseTex(g_stats);
    ReleaseNotices();
    g_bgScale = 0;
    g_dirty = true;
    g_dev = nullptr;
}

// Copia a imagem para a textura (recria se o tamanho mudou).
bool Upload(IDirect3DDevice9* dev, const overlay_draw::Image& img, IDirect3DTexture9** tex, int* tw, int* th) {
    if (img.w <= 0 || img.h <= 0) return false;
    if (*tex && (*tw != img.w || *th != img.h)) SafeRelease(*tex);
    if (!*tex) {
        HRESULT hr = dev->CreateTexture(img.w, img.h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, tex, nullptr);
        if (FAILED(hr)) {
            LOG_E("[Overlay] Textura %dx%d falhou (0x%08lX)", img.w, img.h, static_cast<unsigned long>(hr));
            return false;
        }
        *tw = img.w;
        *th = img.h;
    }
    D3DLOCKED_RECT lr = {};
    if (FAILED((*tex)->LockRect(0, &lr, nullptr, 0))) return false;
    for (int y = 0; y < img.h; ++y)
        memcpy(static_cast<uint8_t*>(lr.pBits) + y * lr.Pitch, &img.px[static_cast<size_t>(y) * img.w], img.w * 4u);
    (*tex)->UnlockRect(0);
    return true;
}

bool Upload(IDirect3DDevice9* dev, const overlay_draw::Image& img, Tex* t) { return Upload(dev, img, &t->t, &t->w, &t->h); }

std::wstring ExeName() {
    static const bool gog = [] {
        MEMORYSTATUSEX ms = {sizeof(ms)};
        return GlobalMemoryStatusEx(&ms) && (ms.ullTotalVirtual >> 20) > 3072;  // so o exe da GOG tem 4 GB (LAA)
    }();
    return gog ? L"GOG" : L"Steam";
}

overlay_draw::Panel View() {
    overlay_draw::Panel p = overlay_items::MakeView(Items(), g_values, g_state, [](const Item& it) { return LiveNow(it); });
    p.version = overlay_draw::Widen(SR2FIX_VERSION);
    p.exe = ExeName();
    return p;
}

void Quad(IDirect3DDevice9* dev, IDirect3DTexture9* tex, float x, float y, int w, int h, float alpha) {
    if (!tex || alpha <= 0.0f) return;
    BYTE a = static_cast<BYTE>(std::lround(std::min(1.0f, alpha) * 255));
    DWORD c = D3DCOLOR_ARGB(a, a, a, a);  // textura pre-multiplicada: cor e alfa caem juntos
    x = std::floor(x) - 0.5f, y = std::floor(y) - 0.5f;  // centro do pixel em D3D9 fica em .0
    Vtx v[4] = {{x, y, 0, 1, c, 0, 0}, {x + w, y, 0, 1, c, 1, 0}, {x, y + h, 0, 1, c, 0, 1}, {x + w, y + h, 0, 1, c, 1, 1}};
    dev->SetTexture(0, tex);
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vtx));
}

bool HasNotices() {
    AcquireSRWLockShared(&g_noteLock);
    bool any = !g_notes.empty();
    ReleaseSRWLockShared(&g_noteLock);
    return any;
}

// Estado completo para desenhar quadrados 2D. Nada do que o jogo deixou ligado pode vazar; quem chama restaura depois.
void SetupState(IDirect3DDevice9* dev, const D3DSURFACE_DESC& d, IDirect3DSurface9* bb) {
    dev->SetRenderTarget(0, bb);
    D3DVIEWPORT9 vp = {0, 0, d.Width, d.Height, 0.0f, 1.0f};
    dev->SetViewport(&vp);
    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_LIGHTING, FALSE);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    dev->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);  // alfa pre-multiplicado
    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    dev->SetVertexShader(nullptr);
    dev->SetPixelShader(nullptr);
    dev->SetFVF(kFvf);
    dev->SetTexture(1, nullptr);
    dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    dev->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
    dev->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
}

// Prepara as texturas do painel para a escala s. false = falhou (overlay desligado ate o proximo Reset).
bool PreparePanel(IDirect3DDevice9* dev, float s) {
    const bool english = ui_lang::English();
    if (g_bgScale != s || !g_bg.t || g_bgEnglish != english) {
        overlay_draw::Image img;
        LARGE_INTEGER t0, t1;
        QueryPerformanceCounter(&t0);
        if (!overlay_draw::Background(View(), s, &img) || !Upload(dev, img, &g_bg)) return false;
        QueryPerformanceCounter(&t1);
        g_bgScale = s;
        g_bgEnglish = english;
        g_dirty = true;
        g_statsAt = 0;
        LOG_I("[Overlay] Painel desenhado em escala %.2f (%dx%d, %.1f ms)", s, img.w, img.h,
              1000.0 * static_cast<double>(t1.QuadPart - t0.QuadPart) / static_cast<double>(g_freq.QuadPart));
    }
    if (g_dirty) {
        overlay_draw::Image img;
        if (!overlay_draw::Content(View(), s, &img) || !Upload(dev, img, &g_content)) return false;
        g_dirty = false;
    }
    DWORD now = GetTickCount();
    if (!g_stats.t || now - g_statsAt >= kStatsEveryMs) {
        g_statsAt = now;
        wchar_t fps[16], clock[16] = L"--:--";
        swprintf(fps, 16, L"%.0f", g_frameMs > 0 ? 1000.0 / g_frameMs : 0.0);
        int h = 0, m = 0;
        if (game_clock::Now(&h, &m)) swprintf(clock, 16, L"%02d:%02d", h, m);
        overlay_draw::Image img;
        if (!overlay_draw::Stats(fps, clock, s, &img) || !Upload(dev, img, &g_stats)) return false;
    }
    return true;
}

// Desenha os avisos, do mais velho para o mais novo. As texturas nascem e morrem so aqui, na thread do Present.
void DrawNotices(IDirect3DDevice9* dev, float s, float W, float areaL, float areaR) {
    if (!g_s.notify) return;
    DWORD now = GetTickCount();
    AcquireSRWLockExclusive(&g_noteLock);
    while (!g_notes.empty() && static_cast<int>(g_notes.front().until - now) <= 0) {
        SafeRelease(g_notes.front().tex);
        g_notes.pop_front();
    }
    float y = std::floor(overlay_draw::kNoticeY * s);
    for (Notice& n : g_notes) {
        if (!n.tex || n.scale != s) {
            std::wstring label, state;
            overlay_draw::SplitNotice(overlay_draw::Widen(n.text), &label, &state);
            overlay_draw::Image img;
            if (!overlay_draw::Notice(label, state, s, &img) || !Upload(dev, img, &n.tex, &n.w, &n.h)) continue;
            n.scale = s;
        }
        float left = static_cast<float>(static_cast<int>(n.until - now));
        float in = static_cast<float>(now - n.start);
        float a = std::min(left < kNoticeFadeMs ? left / kNoticeFadeMs : 1.0f, in < kNoticeInMs ? in / kNoticeInMs : 1.0f);
        float x = std::floor((areaL + areaR - n.w) / 2);  // centrado no espaco livre
        if (x < 0 || x + n.w > W) x = std::floor((W - n.w) / 2);
        Quad(dev, n.tex, x, y, n.w, n.h, a);
        y += n.h + std::floor(overlay_draw::kNoticeGap * s);
    }
    ReleaseSRWLockExclusive(&g_noteLock);
}

// Salva o estado do jogo num state block, desenha painel e avisos no backbuffer e devolve tudo como estava. O render target
// nao entra no state block e e salvo a parte.
void Draw(IDirect3DDevice9* dev) {
    IDirect3DSurface9* bb = nullptr;
    if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return;
    D3DSURFACE_DESC d;
    if (FAILED(bb->GetDesc(&d))) {
        bb->Release();
        return;
    }
    if (g_dev != dev) {
        ReleaseAll();
        g_dev = dev;
    }
    if (!g_drawInit) {
        g_drawInit = true;
        if (!overlay_draw::Init()) {
            LOG_E("[Overlay] GDI+ nao iniciou; overlay sem desenho");
            g_failed = true;
            bb->Release();
            return;
        }
    }
    if (!g_sb && FAILED(dev->CreateStateBlock(D3DSBT_ALL, &g_sb))) {
        LOG_E("[Overlay] CreateStateBlock falhou; overlay desligado ate o proximo Reset");
        g_failed = true;
        bb->Release();
        return;
    }
    const float W = static_cast<float>(d.Width), H = static_cast<float>(d.Height);
    // escala pela altura, sem deixar o painel sair da tela
    float s = H / kBaseHeight * g_s.scale;
    s = std::min(s, H / (overlay_draw::kPanelH + 40.0f));
    s = std::min(s, W / (overlay_draw::kPanelW + 80.0f));
    s = std::round(s * 100.0f) / 100.0f;
    bool panelRight = g_s.corner == 1 || g_s.corner == 3, panelBottom = g_s.corner >= 2;
    bool showPanel = g_anim > 0.0;
    if (showPanel && !PreparePanel(dev, s)) {
        g_failed = true;
        bb->Release();
        return;
    }

    IDirect3DSurface9* oldRt = nullptr;
    dev->GetRenderTarget(0, &oldRt);
    g_sb->Capture();
    SetupState(dev, d, bb);
    if (SUCCEEDED(dev->BeginScene())) {
        if (showPanel) {
            float a = static_cast<float>(g_anim);
            a = a * a * (3 - 2 * a);  // suave nas pontas
            float px = std::floor(panelRight ? W - (overlay_draw::kPanelX + overlay_draw::kPanelW) * s : overlay_draw::kPanelX * s);
            float py = std::floor(panelBottom ? H - (overlay_draw::kPanelY + overlay_draw::kPanelH) * s : overlay_draw::kPanelY * s);
            px += std::floor((1.0f - a) * -12.0f * s * (panelRight ? -1.0f : 1.0f));  // entra deslizando de leve
            float m = std::ceil(overlay_draw::kShadow * s);
            Quad(dev, g_bg.t, px - m, py - m, g_bg.w, g_bg.h, a);
            Quad(dev, g_content.t, px, py, g_content.w, g_content.h, a);
            Quad(dev, g_stats.t, px + std::floor(overlay_draw::kStatsX * s), py + std::floor(overlay_draw::StatsY() * s),
                 g_stats.w, g_stats.h, a);
        }
        // com o painel aberto, os avisos ficam no espaco ao lado dele
        float areaL = 0, areaR = W;
        if (showPanel) {
            float panelW = (overlay_draw::kPanelX + overlay_draw::kPanelW) * s;
            if (panelRight) areaR = W - panelW;
            else areaL = panelW;
        }
        DrawNotices(dev, s, W, areaL, areaR);
        dev->EndScene();
    }
    g_sb->Apply();
    dev->SetRenderTarget(0, oldRt);
    SafeRelease(oldRt);
    bb->Release();
}

void PushPad(overlay_menu::Input in) {
    AcquireSRWLockExclusive(&g_padLock);
    if (g_padQueue.size() < 64) g_padQueue.push_back(in);
    ReleaseSRWLockExclusive(&g_padLock);
}

}  // namespace

void Configure(const Settings& s, const std::wstring& iniPath) {
    g_s = s;
    g_ini = iniPath;
    ui_lang::Set(s.language);
    QueryPerformanceFrequency(&g_freq);
    if (s.enabled)
        LOG_I("[Overlay] Ligado: painel na tecla 0x%02X (e Back + D-pad para baixo no controle, se [Pad] Down=overlay); "
              "avisos na tela %s",
              s.key, s.notify ? "ligados" : "desligados");
}

void Reload(const Settings& s) {
    bool enabled = g_s.enabled;
    g_s = s;
    ui_lang::Set(s.language);
    g_s.enabled = enabled;  // ligar/desligar so ao reabrir (o device precisa ser criado preparado)
}

bool Enabled() { return g_s.enabled; }

void AdjustCreateFlags(DWORD* flags) {
    if (!g_s.enabled || !flags || !(*flags & D3DCREATE_PUREDEVICE)) return;
    *flags &= ~static_cast<DWORD>(D3DCREATE_PUREDEVICE);
    LOG_I("[Overlay] D3DCREATE_PUREDEVICE removido para poder salvar e restaurar o estado do jogo");
}

// Mede o tempo de quadro, le a entrada e anima o fade. Com o painel fechado e sem avisos, nao toca no device.
void OnPresent(IDirect3DDevice9* dev) {
    if (!g_s.enabled || !dev) return;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (g_lastFrame.QuadPart && g_freq.QuadPart) {
        double ms = 1000.0 * static_cast<double>(now.QuadPart - g_lastFrame.QuadPart) / static_cast<double>(g_freq.QuadPart);
        g_frameMs = g_frameMs > 0 ? g_frameMs * 0.9 + ms * 0.1 : ms;
    }
    if (g_lastFrame.QuadPart && g_freq.QuadPart)
        g_dtMs = 1000.0 * static_cast<double>(now.QuadPart - g_lastFrame.QuadPart) / static_cast<double>(g_freq.QuadPart);
    g_lastFrame = now;
    PollInput();
    double step = std::min(g_dtMs, 100.0) / kPanelFadeMs;
    g_anim = g_open ? std::min(1.0, g_anim + step) : std::max(0.0, g_anim - step);
    if (g_failed) return;
    if (g_anim <= 0.0 && !HasNotices()) return;  // nada na tela: custo zero
    Draw(dev);
}

void OnReset() {
    SafeRelease(g_sb);  // recriado no proximo quadro; as texturas (MANAGED) sobrevivem ao Reset
    g_failed = false;
}

// Pode ser chamado de qualquer thread: so guarda o texto. A textura e criada no DrawNotices.
void Notify(const char* fmt, ...) {
    if (!g_s.enabled || !g_s.notify) return;
    char b[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    AcquireSRWLockExclusive(&g_noteLock);
    DWORD now = GetTickCount();
    g_notes.push_back({b, now, now + kNoticeMs, nullptr, 0, 0, 0.0f});
    while (g_notes.size() > kMaxNotices) {
        // a textura so pode ser solta na thread do Present: o aviso velho so encurta
        Notice& old = g_notes.front();
        if (!old.tex) {
            g_notes.pop_front();
            continue;
        }
        if (static_cast<int>(old.until - now) > static_cast<int>(kNoticeFadeMs)) old.until = now + kNoticeFadeMs;
        break;
    }
    ReleaseSRWLockExclusive(&g_noteLock);
}

// Roda na thread que le o XInput. Com o painel aberto, transforma os botoes em entradas do menu e os esconde do jogo.
uint16_t FilterPad(unsigned index, uint16_t buttons) {
    if (!g_s.enabled || index >= 4) return buttons;
    if (!g_open) {
        // depois de fechar: botoes ainda segurados (ex. o B que fechou) so chegam ao jogo depois de soltos
        g_padHeld[index] &= buttons;
        g_padPrev[index] = buttons;
        return buttons & static_cast<uint16_t>(~g_padHeld[index]);
    }
    DWORD now = GetTickCount();
    uint16_t pressed = buttons & static_cast<uint16_t>(~g_padPrev[index]);
    struct M {
        uint16_t bit;
        overlay_menu::Input in;
        bool repeat;
    };
    static const M map[] = {{kPadUp, overlay_menu::kUp, true},          {kPadDown, overlay_menu::kDown, true},
                            {kPadLeft, overlay_menu::kLeft, true},      {kPadRight, overlay_menu::kRight, true},
                            {kPadA, overlay_menu::kAccept, false},       {kPadB, overlay_menu::kClose, false},
                            {kPadLB, overlay_menu::kPrevPage, false},    {kPadRB, overlay_menu::kNextPage, false}};
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); ++i) {
        const M& m = map[i];
        if (pressed & m.bit) {
            PushPad(m.in);
            g_padPressAt[index][i] = g_padRepeatAt[index][i] = now;
        } else if (m.repeat && (buttons & m.bit) && now - g_padPressAt[index][i] >= kRepeatDelayMs &&
                   now - g_padRepeatAt[index][i] >= kRepeatEveryMs) {
            PushPad(m.in);
            g_padRepeatAt[index][i] = now;
        }
    }
    g_padPrev[index] = buttons;
    g_padHeld[index] = buttons & kPadNav;
    return buttons & static_cast<uint16_t>(~kPadNav);
}

}  // namespace overlay
}  // namespace sr2fix
