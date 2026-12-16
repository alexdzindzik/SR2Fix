#include "fixes/shadow_fix.h"

#include <intrin.h>
#include <string.h>
#include <windows.h>

#include "core/log.h"
#include "fixes/overlay.h"
#include "fixes/ui_lang.h"
#include "fixes/shadow_soft_math.h"
#include "shaders/shadow_soft_12.h"
#include "shaders/shadow_soft_16.h"
#include "shaders/shadow_soft_8.h"
#include "fixes/toggle_rules.h"

namespace sr2fix {
namespace shadow_fix {
namespace {

// O jogo cria o mapa de sombras como textura de profundidade D24S8 de 960x960 (mais um render target de cor do
// mesmo tamanho) e desenha nele com viewport fixo de 960. Aqui: cria os dois maiores e escala os viewports e
// recortes enquanto o mapa de sombras esta ligado. Filtro: a placa compara profundidade em 2x2 (PCF) quando a
// textura de profundidade e lida com filtro LINEAR; forcamos LINEAR no estagio onde o mapa esta.
const UINT kGameSize = 960;
int g_mapSize = 0;
bool g_pcf = false;
DWORD g_aniso = 0;  // filtro anisotropico nas texturas comuns (0/1 = como o jogo)
LONG g_anisoLogs = 0;

const int kCreateTexture = 23, kCreateRenderTarget = 28, kSetDepthStencil = 39, kSetViewport = 47, kSetTexture = 65,
          kSetSamplerState = 69, kSetScissorRect = 75, kCreatePixelShader = 106, kSetPixelShader = 107, kSetPixelShaderConstantF = 109;
typedef HRESULT(STDMETHODCALLTYPE* CreateTextureFn)(IDirect3DDevice9*, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL,
                                                     IDirect3DTexture9**, HANDLE*);
typedef HRESULT(STDMETHODCALLTYPE* CreateRTFn)(IDirect3DDevice9*, UINT, UINT, D3DFORMAT, D3DMULTISAMPLE_TYPE, DWORD, BOOL,
                                                IDirect3DSurface9**, HANDLE*);
typedef HRESULT(STDMETHODCALLTYPE* SetDSFn)(IDirect3DDevice9*, IDirect3DSurface9*);
typedef HRESULT(STDMETHODCALLTYPE* SetViewportFn)(IDirect3DDevice9*, const D3DVIEWPORT9*);
typedef HRESULT(STDMETHODCALLTYPE* SetTextureFn)(IDirect3DDevice9*, DWORD, IDirect3DBaseTexture9*);
typedef HRESULT(STDMETHODCALLTYPE* SetSamplerFn)(IDirect3DDevice9*, DWORD, D3DSAMPLERSTATETYPE, DWORD);
typedef HRESULT(STDMETHODCALLTYPE* SetScissorFn)(IDirect3DDevice9*, const RECT*);
CreateTextureFn o_CreateTexture = nullptr;
CreateRTFn o_CreateRT = nullptr;
SetDSFn o_SetDS = nullptr;
SetViewportFn o_SetViewport = nullptr;
SetTextureFn o_SetTexture = nullptr;
SetSamplerFn o_SetSampler = nullptr;
SetScissorFn o_SetScissor = nullptr;
typedef HRESULT(STDMETHODCALLTYPE* SetPsConstFn)(IDirect3DDevice9*, UINT, const float*, UINT);
SetPsConstFn o_SetPsConst = nullptr;
typedef HRESULT(STDMETHODCALLTYPE* SetPsFn)(IDirect3DDevice9*, IDirect3DPixelShader9*);
SetPsFn o_SetPs = nullptr;
typedef HRESULT(STDMETHODCALLTYPE* CreatePsFn)(IDirect3DDevice9*, const DWORD*, IDirect3DPixelShader9**);
CreatePsFn o_CreatePs = nullptr;

// Borda suave: quando o jogo cria o combinador "intz" (reconhecido pelo bytecode, ver shadow_soft_math.h), criamos
// tambem as tres variantes do nosso (8/12/16 leituras). No SetPixelShader do combinador entra a nossa, com os
// parametros em c220. Qualquer falha (bytecode diferente, criacao recusada) deixa o shader do jogo.
SoftSettings g_soft;
volatile bool g_softOn = false;              // estado atual (Soft do ini, alternado pela tecla)
IDirect3DPixelShader9* g_gameIntz = nullptr; // combinador do jogo
IDirect3DPixelShader9* g_softPs[3] = {};     // 8, 12, 16 leituras
bool g_softKeyDown = false;
LONG g_softLogs = 0;
const UINT kSoftConst = 220;

int TapIndex(int taps) { return taps == 8 ? 0 : taps == 16 ? 2 : 1; }

bool GameFocused() {
    DWORD pid = 0;
    HWND w = GetForegroundWindow();
    return w && GetWindowThreadProcessId(w, &pid) && pid == GetCurrentProcessId();
}

IDirect3DBaseTexture9* volatile g_shadowTex = nullptr;
IDirect3DSurface9* volatile g_shadowSurf = nullptr;
volatile UINT g_size = kGameSize;  // tamanho real do mapa criado
bool g_inShadow = false;           // so a thread de render mexe
bool g_stageShadow[20] = {};
LONG g_vpLogs = 0, g_filterLogs = 0;
// Diagnostico (log debug): o combinador de sombras do jogo escolhe o caminho pela constante c34 do pixel shader
// (x != 0: Fetch4; y != 0: 4 leituras com passo fixo de 1/960; os dois 0: 1 leitura com comparacao da placa).
float g_c34[4] = {};
LONG g_c34Logs = 0;
IDirect3DPixelShader9* g_curPs = nullptr;
struct PsInfo { IDirect3DPixelShader9* ps; bool combiner; bool logged; UINT size; };
PsInfo g_psSeen[32] = {};
int g_psSeenCount = 0;
LONG g_psLogs = 0;

bool Contains(const BYTE* b, UINT n, const char* s) {
    size_t m = strlen(s);
    for (UINT i = 0; i + m <= n; ++i)
        if (memcmp(b + i, s, m) == 0) return true;
    return false;
}

// Diz se o shader e um combinador de sombras. Ler o bytecode e caro: o resultado fica guardado por ponteiro.
PsInfo* Classify(IDirect3DPixelShader9* ps) {
    for (int i = 0; i < g_psSeenCount; ++i)
        if (g_psSeen[i].ps == ps) return &g_psSeen[i];
    if (g_psSeenCount >= 32) return nullptr;
    PsInfo& e = g_psSeen[g_psSeenCount++];
    e.ps = ps;
    UINT n = 0;
    if (SUCCEEDED(ps->GetFunction(nullptr, &n)) && n > 0 && n < 65536) {
        static BYTE buf[65536];  // so a thread de render chama
        if (SUCCEEDED(ps->GetFunction(buf, &n))) {
            e.combiner = Contains(buf, n, "Shadow_fade_params");
            e.size = n;
        }
    }
    return &e;
}

bool ShadowOnPixelStage();

// Com o mapa num estagio de pixel: registra (uma vez por shader) quem le o mapa e, no combinador, o caminho.
void NoteShadowUse() {
    if (!g_curPs || g_psLogs >= 24 || !ShadowOnPixelStage()) return;
    PsInfo* e = Classify(g_curPs);
    if (!e || e->logged) return;
    e->logged = true;
    ++g_psLogs;
    // tamanho do bytecode diz a variante do combinador (patch.vpp_pc): 1728 generico, 1336 df16, 1168 df24,
    // 976 intz, 992 rawz
    LOG_D("[Sombras] Shader %p (%u bytes) le o mapa: %s; c34 = %.3f %.3f", static_cast<void*>(g_curPs), e->size,
          e->combiner ? "combinador de sombras" : "outro shader", g_c34[0], g_c34[1]);
}

int StageIndex(DWORD s) {
    if (s < 16) return static_cast<int>(s);
    if (s >= D3DVERTEXTEXTURESAMPLER0 && s <= D3DVERTEXTEXTURESAMPLER3) return 16 + static_cast<int>(s - D3DVERTEXTEXTURESAMPLER0);
    return -1;
}

bool PatchVtable(void* obj, int index, void* hook, void** orig) {
    void** vt = *static_cast<void***>(obj);
    if (vt[index] == hook) return true;
    DWORD old = 0;
    if (!VirtualProtect(&vt[index], sizeof(void*), PAGE_READWRITE, &old)) return false;
    if (!*orig) *orig = vt[index];
    vt[index] = hook;
    VirtualProtect(&vt[index], sizeof(void*), old, &old);
    return true;
}

bool Scaled() { return g_size != kGameSize; }
DWORD Scale(DWORD v) { return static_cast<DWORD>((static_cast<unsigned long long>(v) * g_size) / kGameSize); }

// Reconhece o mapa de sombras pelo tamanho (960) e uso (profundidade) e cria maior. Se a placa recusar, volta a 960.
HRESULT STDMETHODCALLTYPE H_CreateTexture(IDirect3DDevice9* d, UINT w, UINT h, UINT lv, DWORD usage, D3DFORMAT f,
                                          D3DPOOL pool, IDirect3DTexture9** out, HANDLE* sh) {
    bool shadow = w == kGameSize && h == kGameSize && (usage & D3DUSAGE_DEPTHSTENCIL);
    if (!shadow) return o_CreateTexture(d, w, h, lv, usage, f, pool, out, sh);
    UINT size = g_mapSize > static_cast<int>(kGameSize) ? static_cast<UINT>(g_mapSize) : kGameSize;
    HRESULT hr = o_CreateTexture(d, size, size, lv, usage, f, pool, out, sh);
    if (FAILED(hr) && size != kGameSize) {
        LOG_W("[Sombras] Mapa de %ux%u recusado pela placa (0x%08lX); usando 960", size, size, static_cast<unsigned long>(hr));
        size = kGameSize;
        hr = o_CreateTexture(d, size, size, lv, usage, f, pool, out, sh);
    }
    if (SUCCEEDED(hr) && out && *out) {
        IDirect3DSurface9* s = nullptr;
        if (SUCCEEDED((*out)->GetSurfaceLevel(0, &s)) && s) s->Release();  // a textura mantem a superficie viva
        g_shadowTex = *out;
        g_shadowSurf = s;
        g_size = size;
        LOG_I("[Sombras] Mapa de sombras criado em %ux%u (o jogo pediu 960x960, formato %d)", size, size, f);
    }
    return hr;
}

// O alvo de cor do mapa precisa ter o mesmo tamanho da profundidade, senao o D3D9 recusa o par.
HRESULT STDMETHODCALLTYPE H_CreateRT(IDirect3DDevice9* d, UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE ms, DWORD q,
                                     BOOL lock, IDirect3DSurface9** out, HANDLE* sh) {
    if (w == kGameSize && h == kGameSize && Scaled()) {
        HRESULT hr = o_CreateRT(d, g_size, g_size, f, ms, q, lock, out, sh);
        if (SUCCEEDED(hr)) {
            LOG_I("[Sombras] Alvo de cor do mapa de sombras criado em %ux%u", g_size, g_size);
            return hr;
        }
    }
    return o_CreateRT(d, w, h, f, ms, q, lock, out, sh);
}

// Marca quando o jogo esta desenhando dentro do mapa de sombras; viewport e recorte so sao escalados ai.
HRESULT STDMETHODCALLTYPE H_SetDS(IDirect3DDevice9* d, IDirect3DSurface9* s) {
    g_inShadow = s && s == g_shadowSurf;
    return o_SetDS(d, s);
}

HRESULT STDMETHODCALLTYPE H_SetViewport(IDirect3DDevice9* d, const D3DVIEWPORT9* vp) {
    if (g_inShadow && Scaled() && vp) {
        D3DVIEWPORT9 v = *vp;
        v.X = Scale(v.X);
        v.Y = Scale(v.Y);
        v.Width = Scale(v.Width);
        v.Height = Scale(v.Height);
        if (g_vpLogs < 6) {
            ++g_vpLogs;
            LOG_I("[Sombras] Viewport do mapa %lu,%lu %lux%lu -> %lu,%lu %lux%lu", vp->X, vp->Y, vp->Width, vp->Height, v.X,
                  v.Y, v.Width, v.Height);
        }
        return o_SetViewport(d, &v);
    }
    return o_SetViewport(d, vp);
}

HRESULT STDMETHODCALLTYPE H_SetScissor(IDirect3DDevice9* d, const RECT* r) {
    if (g_inShadow && Scaled() && r) {
        RECT s = {static_cast<LONG>(Scale(r->left)), static_cast<LONG>(Scale(r->top)), static_cast<LONG>(Scale(r->right)),
                  static_cast<LONG>(Scale(r->bottom))};
        return o_SetScissor(d, &s);
    }
    return o_SetScissor(d, r);
}

bool ShadowOnPixelStage() {
    for (int i = 0; i < 16; ++i)
        if (g_stageShadow[i]) return true;
    return false;
}

// So diagnostico: acompanha a constante c34, que diz o caminho usado pelo combinador do jogo.
HRESULT STDMETHODCALLTYPE H_SetPsConst(IDirect3DDevice9* d, UINT start, const float* v, UINT count) {
    if (v && start <= 34 && 34 < start + count) {
        const float* c = v + (34 - start) * 4;
        bool changed = c[0] != g_c34[0] || c[1] != g_c34[1];
        for (int k = 0; k < 4; ++k) g_c34[k] = c[k];
        PsInfo* e = g_curPs ? Classify(g_curPs) : nullptr;
        if (changed && g_c34Logs < 8 && e && e->combiner) {
            ++g_c34Logs;
            LOG_D("[Sombras] Combinador: c34 = %.3f %.3f (caminho %s)", c[0], c[1],
                  c[0] != 0.0f ? "Fetch4" : c[1] != 0.0f ? "4 leituras com passo 1/960" : "comparacao da placa");
        }
    }
    return o_SetPsConst(d, start, v, count);
}

// Combinador do jogo -> o nosso, com os parametros em c220.
HRESULT STDMETHODCALLTYPE H_SetPs(IDirect3DDevice9* d, IDirect3DPixelShader9* ps) {
    g_curPs = ps;
    NoteShadowUse();
    if (ps && ps == g_gameIntz && g_softPs[1]) {
        if (g_soft.enabled && g_soft.toggleKey) {  // a tecla so vale com Soft=1 (compara com o original)
            bool down = (GetAsyncKeyState(g_soft.toggleKey) & 0x8000) != 0;
            if (down && !g_softKeyDown && GameFocused()) {
                g_softOn = !g_softOn;
                LOG_I("[Sombras] Tecla: borda suave %s", g_softOn ? "ligada" : "desligada (combinador do jogo)");
                overlay::Notify(ui_lang::T("Borda suave das sombras: %s"), ui_lang::T(g_softOn ? "LIGADA" : "DESLIGADA"));
            }
            g_softKeyDown = down;
        }
        IDirect3DPixelShader9* mine = g_softPs[TapIndex(g_soft.taps)];
        if (g_softOn && mine) {
            float c[4] = {1.0f / static_cast<float>(g_size), g_soft.radius, g_soft.bias, g_soft.noise ? 1.0f : 0.0f};
            HRESULT hr = o_SetPs(d, mine);
            if (SUCCEEDED(hr)) {
                o_SetPsConst(d, kSoftConst, c, 1);
                if (g_softLogs < 1) {
                    ++g_softLogs;
                    LOG_I("[Sombras] Borda suave em uso: %d leituras, raio %.2f texels do mapa de %u", g_soft.taps,
                          g_soft.radius, g_size);
                }
                return hr;
            }
        }
    }
    return o_SetPs(d, ps);
}

HRESULT STDMETHODCALLTYPE H_CreatePs(IDirect3DDevice9* d, const DWORD* fn, IDirect3DPixelShader9** out) {
    HRESULT hr = o_CreatePs(d, fn, out);
    if (FAILED(hr) || !out || !*out || !shadow_soft::IsGameIntzCombiner(reinterpret_cast<const uint32_t*>(fn)))
        return hr;
    // Combinador do jogo achado: cria (ou recria, se o jogo criar de novo) as nossas variantes
    for (auto*& s : g_softPs) {
        if (s) s->Release();
        s = nullptr;
    }
    const DWORD* src[3] = {reinterpret_cast<const DWORD*>(g_shadowSoft8), reinterpret_cast<const DWORD*>(g_shadowSoft12),
                           reinterpret_cast<const DWORD*>(g_shadowSoft16)};
    bool ok = true;
    for (int i = 0; i < 3; ++i) ok = SUCCEEDED(o_CreatePs(d, src[i], &g_softPs[i])) && g_softPs[i] && ok;
    if (!ok) {
        for (auto*& s : g_softPs) {
            if (s) s->Release();
            s = nullptr;
        }
        g_gameIntz = nullptr;
        LOG_W("[Sombras] Borda suave: a placa recusou o nosso shader; fica o combinador do jogo");
        return hr;
    }
    g_gameIntz = *out;
    LOG_I("[Sombras] Combinador de sombras do jogo (intz) reconhecido; borda suave %s (%d leituras, raio %.2f, F%d alterna)",
          g_softOn ? "LIGADA" : "pronta, desligada (Soft=0)", g_soft.taps, g_soft.radius,
          g_soft.toggleKey >= VK_F1 && g_soft.toggleKey <= VK_F24 ? g_soft.toggleKey - VK_F1 + 1 : 0);
    return hr;
}

// Anota em que estagios o mapa de sombras esta e liga o filtro LINEAR neles (PCF da placa).
HRESULT STDMETHODCALLTYPE H_SetTexture(IDirect3DDevice9* d, DWORD stage, IDirect3DBaseTexture9* t) {
    HRESULT hr = o_SetTexture(d, stage, t);
    int i = StageIndex(stage);
    if (i >= 0) {
        bool sh = t && t == g_shadowTex;
        g_stageShadow[i] = sh;
        if (sh && i < 16) NoteShadowUse();
        if (sh && g_pcf) {
            o_SetSampler(d, stage, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
            o_SetSampler(d, stage, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        }
    }
    return hr;
}

// Mantem LINEAR no mapa mesmo se o jogo pedir outro filtro; nas texturas comuns, aplica o anisotropico.
HRESULT STDMETHODCALLTYPE H_SetSampler(IDirect3DDevice9* d, DWORD stage, D3DSAMPLERSTATETYPE type, DWORD v) {
    int i = StageIndex(stage);
    if (i >= 0 && g_stageShadow[i] && (type == D3DSAMP_MAGFILTER || type == D3DSAMP_MINFILTER)) {
        if (g_filterLogs < 4) {
            ++g_filterLogs;
            LOG_I("[Sombras] Jogo pediu filtro %lu (%s) no estagio %lu do mapa%s", v,
                  type == D3DSAMP_MAGFILTER ? "MAG" : "MIN", stage, g_pcf ? "; usando LINEAR (PCF)" : "");
        }
        if (g_pcf) v = D3DTEXF_LINEAR;
        return o_SetSampler(d, stage, type, v);
    }
    // Filtro anisotropico: so estagios de pixel (0-15) fora do mapa de sombras, e so quando o jogo pede LINEAR na
    // reducao (texturas vistas de longe/inclinadas). POINT (alvos de tela, tabelas) fica como o jogo pediu.
    if (g_aniso > 1 && stage < 16 && !(i >= 0 && g_stageShadow[i]) && type == D3DSAMP_MINFILTER &&
        v == D3DTEXF_LINEAR) {
        o_SetSampler(d, stage, D3DSAMP_MAXANISOTROPY, g_aniso);
        if (g_anisoLogs < 1) {
            ++g_anisoLogs;
            LOG_I("[Texturas] Filtro anisotropico %lux aplicado (primeiro no estagio %lu)", g_aniso, stage);
        }
        v = D3DTEXF_ANISOTROPIC;
    }
    return o_SetSampler(d, stage, type, v);
}

}  // namespace

void ConfigureSoft(const SoftSettings& s) {
    g_soft = s;
    g_soft.taps = shadow_soft::NormalizeTaps(s.taps);
    g_softOn = s.enabled;
}

void ReloadSoft(const SoftSettings& s) {
    bool was = g_soft.enabled;
    bool next = toggle_rules::AfterReload(g_softOn, was, s.enabled);
    g_soft = s;
    g_soft.taps = shadow_soft::NormalizeTaps(s.taps);
    g_softOn = next;
    if (was != s.enabled || g_softLogs) g_softLogs = 0;  // registra de novo o estado em uso
    LOG_I("[Sombras] Borda suave (ini): %s, %d leituras, raio %.2f, vies %.4f, ruido %s%s", s.enabled ? "ligada" : "desligada",
          g_soft.taps, s.radius, s.bias, s.noise ? "sim" : "nao",
          g_gameIntz ? "" : " (combinador do jogo ainda nao reconhecido)");
}

void Configure(int mapSize, bool pcf, int anisotropy) {
    g_mapSize = mapSize;
    g_pcf = pcf;
    g_aniso = anisotropy > 1 ? static_cast<DWORD>(anisotropy) : 0;
}

void OnDeviceCreated(IDirect3DDevice9* dev) {
    if (g_aniso > 1) {
        D3DCAPS9 caps = {};
        if (SUCCEEDED(dev->GetDeviceCaps(&caps)) && (caps.TextureFilterCaps & D3DPTFILTERCAPS_MINFANISOTROPIC) &&
            caps.MaxAnisotropy > 1) {
            if (g_aniso > caps.MaxAnisotropy) g_aniso = caps.MaxAnisotropy;
            LOG_I("[Texturas] Filtro anisotropico %lux (placa aceita ate %lux)", g_aniso, caps.MaxAnisotropy);
        } else {
            LOG_W("[Texturas] Placa sem filtro anisotropico; desligado");
            g_aniso = 0;
        }
    }
    if (g_mapSize <= static_cast<int>(kGameSize) && !g_pcf && g_aniso <= 1 && !g_soft.enabled) return;
    bool ok = PatchVtable(dev, kCreateTexture, reinterpret_cast<void*>(&H_CreateTexture), reinterpret_cast<void**>(&o_CreateTexture)) &&
              PatchVtable(dev, kCreateRenderTarget, reinterpret_cast<void*>(&H_CreateRT), reinterpret_cast<void**>(&o_CreateRT)) &&
              PatchVtable(dev, kSetDepthStencil, reinterpret_cast<void*>(&H_SetDS), reinterpret_cast<void**>(&o_SetDS)) &&
              PatchVtable(dev, kSetViewport, reinterpret_cast<void*>(&H_SetViewport), reinterpret_cast<void**>(&o_SetViewport)) &&
              PatchVtable(dev, kSetScissorRect, reinterpret_cast<void*>(&H_SetScissor), reinterpret_cast<void**>(&o_SetScissor)) &&
              PatchVtable(dev, kSetSamplerState, reinterpret_cast<void*>(&H_SetSampler), reinterpret_cast<void**>(&o_SetSampler)) &&
              PatchVtable(dev, kSetTexture, reinterpret_cast<void*>(&H_SetTexture), reinterpret_cast<void**>(&o_SetTexture)) &&
              PatchVtable(dev, kSetPixelShaderConstantF, reinterpret_cast<void*>(&H_SetPsConst), reinterpret_cast<void**>(&o_SetPsConst)) &&
              PatchVtable(dev, kSetPixelShader, reinterpret_cast<void*>(&H_SetPs), reinterpret_cast<void**>(&o_SetPs)) &&
              PatchVtable(dev, kCreatePixelShader, reinterpret_cast<void*>(&H_CreatePs), reinterpret_cast<void**>(&o_CreatePs));
    LOG_I("[Sombras] Desvios do mapa de sombras: %s (mapa %d, PCF %s)", ok ? "ok" : "FALHOU",
          g_mapSize > static_cast<int>(kGameSize) ? g_mapSize : static_cast<int>(kGameSize), g_pcf ? "sim" : "nao");
}

}  // namespace shadow_fix
}  // namespace sr2fix
