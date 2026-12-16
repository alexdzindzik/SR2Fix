#include "fixes/color_grade.h"

#include <windows.h>

#include <cstring>

#include "core/log.h"
#include "fixes/overlay.h"
#include "fixes/ui_lang.h"
#include "fixes/game_clock.h"
#include "fixes/night_math.h"
#include "fixes/pad_shortcuts.h"
#include "shaders/color_grade_ps.h"

namespace sr2fix {
namespace color_grade {
namespace {

bool g_enabled = false;    // device preparado (gradacao do dia e/ou da noite no ini ao abrir o jogo)
bool g_day = false;        // [Color] Enabled
bool g_night = false;      // [Night] Grade
float g_nightStrength = 1.0f;
bool g_on = true;          // alternado pela tecla
bool g_keyDown = false;
bool g_failed = false;     // erro ao criar recursos: desliga ate o proximo Reset
int g_key = 0x79;
float g_c[7][4] = {};      // constantes c0..c6 do shader
float g_lastWeight = -1.0f;

IDirect3DDevice9* g_dev = nullptr;
IDirect3DPixelShader9* g_ps = nullptr;
IDirect3DTexture9* g_tex = nullptr;
IDirect3DSurface9* g_texSurf = nullptr;
IDirect3DStateBlock9* g_sb = nullptr;
UINT g_w = 0, g_h = 0;
D3DFORMAT g_fmt = D3DFMT_UNKNOWN;
bool g_loggedReady = false;

struct Vtx {
    float x, y, z, rhw, u, v;
};
const DWORD kFvf = D3DFVF_XYZRHW | D3DFVF_TEX1;

template <class T>
void SafeRelease(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

void ReleaseAll() {
    SafeRelease(g_texSurf);
    SafeRelease(g_tex);
    SafeRelease(g_sb);
    SafeRelease(g_ps);
    g_dev = nullptr;
    g_w = g_h = 0;
}

bool Ensure(IDirect3DDevice9* dev, IDirect3DSurface9* bb) {
    D3DSURFACE_DESC d;
    if (FAILED(bb->GetDesc(&d))) return false;
    if (g_dev != dev || d.Width != g_w || d.Height != g_h || d.Format != g_fmt) {
        ReleaseAll();
        g_dev = dev;
        HRESULT hr = dev->CreatePixelShader(reinterpret_cast<const DWORD*>(g_colorGradePs), &g_ps);
        if (FAILED(hr)) {
            LOG_E("[Color] CreatePixelShader falhou (0x%08lX); gradacao desligada", static_cast<unsigned long>(hr));
            return false;
        }
        hr = dev->CreateTexture(d.Width, d.Height, 1, D3DUSAGE_RENDERTARGET, d.Format, D3DPOOL_DEFAULT, &g_tex, nullptr);
        if (FAILED(hr) || FAILED(g_tex->GetSurfaceLevel(0, &g_texSurf))) {
            LOG_E("[Color] Textura %ux%u formato %d falhou (0x%08lX); gradacao desligada", d.Width, d.Height, d.Format,
                  static_cast<unsigned long>(hr));
            return false;
        }
        hr = dev->CreateStateBlock(D3DSBT_ALL, &g_sb);
        if (FAILED(hr)) {
            LOG_E("[Color] CreateStateBlock falhou (0x%08lX); gradacao desligada", static_cast<unsigned long>(hr));
            return false;
        }
        g_w = d.Width;
        g_h = d.Height;
        g_fmt = d.Format;
        if (!g_loggedReady) {
            g_loggedReady = true;
            LOG_I("[Color] Gradacao pronta: %ux%u, formato %d", g_w, g_h, g_fmt);
        }
    }
    return true;
}

void Draw(IDirect3DDevice9* dev) {
    IDirect3DSurface9* bb = nullptr;
    if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return;
    if (!Ensure(dev, bb)) {
        g_failed = true;
        ReleaseAll();
        bb->Release();
        return;
    }
    if (FAILED(dev->StretchRect(bb, nullptr, g_texSurf, nullptr, D3DTEXF_NONE))) {
        bb->Release();
        return;
    }
    IDirect3DSurface9* oldRt = nullptr;
    IDirect3DSurface9* oldDs = nullptr;
    dev->GetRenderTarget(0, &oldRt);
    dev->GetDepthStencilSurface(&oldDs);
    g_sb->Capture();

    dev->SetRenderTarget(0, bb);
    dev->SetDepthStencilSurface(nullptr);
    D3DVIEWPORT9 vp = {0, 0, g_w, g_h, 0.0f, 1.0f};
    dev->SetViewport(&vp);
    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    dev->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
    dev->SetVertexShader(nullptr);
    dev->SetPixelShader(g_ps);
    dev->SetFVF(kFvf);
    dev->SetTexture(0, g_tex);
    dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
    dev->SetPixelShaderConstantF(0, &g_c[0][0], 7);

    // Meio pixel de deslocamento: em D3D9 o centro do pixel fica em .0, nao em .5.
    const float l = -0.5f, t = -0.5f, r = g_w - 0.5f, b = g_h - 0.5f;
    Vtx q[4] = {{l, t, 0, 1, 0, 0}, {r, t, 0, 1, 1, 0}, {l, b, 0, 1, 0, 1}, {r, b, 0, 1, 1, 1}};
    if (SUCCEEDED(dev->BeginScene())) {
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(Vtx));
        dev->EndScene();
    }

    g_sb->Apply();
    dev->SetRenderTarget(0, oldRt);
    dev->SetDepthStencilSurface(oldDs);
    SafeRelease(oldRt);
    SafeRelease(oldDs);
    bb->Release();
}

bool GameHasFocus() {
    DWORD pid = 0;
    HWND fg = GetForegroundWindow();
    if (fg) GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

void SetConstants(const Config& cfg) {
    float c[7][4] = {
        {cfg.colorSaturation, cfg.colorContrast, cfg.colorExposure, cfg.colorEnabled ? cfg.colorStrength : 0.0f},
        {cfg.colorSky[0], cfg.colorSky[1], cfg.colorSky[2], cfg.colorSkyAmount},
        {cfg.colorSkyThreshold, cfg.colorSkySoftness, cfg.colorVibrance, cfg.colorSkyBlueBias},
        {cfg.colorShadow[0], cfg.colorShadow[1], cfg.colorShadow[2], cfg.colorShadowAmount},
        {cfg.nightGradeTint[0], cfg.nightGradeTint[1], cfg.nightGradeTint[2], cfg.nightGradeTintAmount},
        {cfg.nightGradeCrush / 0.35f, cfg.nightGradeSaturation, cfg.nightGradeKeepWarm, 0.0f},
        {1.0f - cfg.nightGradeCrush, 0.0f, 0.0f, 0.0f},
    };
    // tom da noite dividido pelo proprio brilho: no shader basta multiplicar pelo brilho do pixel
    float l = 0.2126f * c[4][0] + 0.7152f * c[4][1] + 0.0722f * c[4][2];
    for (int i = 0; i < 3; ++i) c[4][i] /= (l > 0.001f ? l : 0.001f);
    memcpy(g_c, c, sizeof(g_c));
    g_day = cfg.colorEnabled;
    g_night = cfg.nightGrade;
    g_nightStrength = cfg.nightGradeStrength;
}

// Peso da noite neste quadro (0 de dia). Atualiza c5.w.
float NightWeight() {
    if (!g_night) return 0.0f;
    int h = 0, m = 0;
    if (!game_clock::Now(&h, &m)) return 0.0f;
    float w = g_nightStrength * night::Weight(h, m);
    if ((w > 0.0f) != (g_lastWeight > 0.0f) || (w >= g_nightStrength) != (g_lastWeight >= g_nightStrength))
        LOG_I("[Noite] Gradacao da noite: peso %.2f as %02d:%02d", w, h, m);
    g_lastWeight = w;
    return w;
}

}  // namespace

void Configure(const Config& cfg) {
    g_enabled = cfg.colorEnabled || cfg.nightGrade;
    g_key = cfg.colorToggleKey;
    SetConstants(cfg);
    if (cfg.colorEnabled)
        LOG_I("[Color] Gradacao ativa: saturacao %.2f, vibrancia %.2f, contraste %.2f, exposicao %.2f, forca %.2f; "
              "ceu (%.2f, %.2f, %.2f) x %.2f a partir de %.2f; sombras x %.2f; tecla 0x%02X liga/desliga",
              cfg.colorSaturation, cfg.colorVibrance, cfg.colorContrast, cfg.colorExposure, cfg.colorStrength,
              cfg.colorSky[0], cfg.colorSky[1], cfg.colorSky[2], cfg.colorSkyAmount, cfg.colorSkyThreshold,
              cfg.colorShadowAmount, g_key);
    if (cfg.nightGrade)
        LOG_I("[Noite] Gradacao da noite ativa: forca %.2f, tom (%.2f, %.2f, %.2f) x %.2f, pretos %.2f, saturacao "
              "%.2f, luzes quentes %.2f; das 19h as 7h (cheia das 21h as 5h); tecla 0x%02X liga/desliga",
              cfg.nightGradeStrength, cfg.nightGradeTint[0], cfg.nightGradeTint[1], cfg.nightGradeTint[2],
              cfg.nightGradeTintAmount, cfg.nightGradeCrush, cfg.nightGradeSaturation, cfg.nightGradeKeepWarm, g_key);
}

bool Enabled() { return g_enabled; }

bool Reload(const Config& cfg) {
    if (!g_enabled) return !cfg.colorEnabled && !cfg.nightGrade;  // o device foi criado sem preparo para a gradacao
    // Uma tecla so para as duas gradacoes: mudar [Color] Enabled ou [Night] Grade no ini religa; o resto nao mexe.
    if (cfg.colorEnabled != g_day || cfg.nightGrade != g_night) g_on = true;
    SetConstants(cfg);
    g_key = cfg.colorToggleKey;
    LOG_I("[Color] Valores do ini aplicados ao vivo (dia %s, noite %s)", g_day ? "ligada" : "desligada",
          g_night ? "ligada" : "desligada");
    if (!g_on) LOG_I("[Color] Continua desligada pela tecla");
    return true;
}

void AdjustCreateFlags(DWORD* flags) {
    if (!g_enabled || !flags || !(*flags & D3DCREATE_PUREDEVICE)) return;
    *flags &= ~static_cast<DWORD>(D3DCREATE_PUREDEVICE);
    LOG_I("[Color] D3DCREATE_PUREDEVICE removido para poder salvar e restaurar o estado do jogo");
}

void OnPresent(IDirect3DDevice9* dev) {
    if (!g_enabled || !dev) return;
    bool down = (GetAsyncKeyState(g_key) & 0x8000) != 0;
    bool pad = pad_shortcuts::Take(pad_shortcuts::kColor);
    if ((down && !g_keyDown && GameHasFocus()) || pad) {
        g_on = !g_on;
        LOG_I("[Color] Gradacao %s %s", g_on ? "ligada" : "desligada", pad ? "pelo controle" : "pela tecla");
        overlay::Notify(ui_lang::T(g_night ? "Cor e noite: %s" : "Cor: %s"), ui_lang::T(g_on ? "LIGADA" : "DESLIGADA"));
    }
    g_keyDown = down;
    if (!g_on || g_failed) return;
    float w = NightWeight();
    if (!g_day && w <= 0.0f) return;  // so a gradacao da noite e e dia: nada a desenhar
    g_c[5][3] = w;
    Draw(dev);
}

void OnReset() {
    ReleaseAll();
    g_failed = false;
}

}  // namespace color_grade
}  // namespace sr2fix
