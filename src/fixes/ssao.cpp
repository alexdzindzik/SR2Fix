#include "fixes/ssao.h"

#include <windows.h>

#include <cstring>
#include <string>

#include "core/log.h"
#include "shaders/ssao_ps_ao.h"
#include "shaders/ssao_ps_blur.h"
#include "shaders/ssao_vs_main.h"

namespace sr2fix {
namespace ssao {
namespace {

Settings g_s;
SRWLOCK g_lock = SRWLOCK_INIT;

typedef HRESULT(STDMETHODCALLTYPE* CreateShaderFn)(IDirect3DDevice9*, const DWORD*, void**);
typedef HRESULT(STDMETHODCALLTYPE* SetShaderFn)(IDirect3DDevice9*, void*);
typedef HRESULT(STDMETHODCALLTYPE* SetConstFn)(IDirect3DDevice9*, UINT, const float*, UINT);
typedef HRESULT(STDMETHODCALLTYPE* SetTextureFn)(IDirect3DDevice9*, DWORD, IDirect3DBaseTexture9*);
CreateShaderFn o_CreateVS, o_CreatePS;
SetShaderFn o_SetVS, o_SetPS;
SetConstFn o_SetVSConst, o_SetPSConst;
SetTextureFn o_SetTexture;

// Shaders do jogo, reconhecidos pelos nomes das constantes.
void* g_gameAoPs = nullptr;       // calcula o AO do jogo (ssao_focalLen...), le a profundidade linear em s0
void* g_gameAoVs = nullptr;       // vertex shader do AO do jogo (tambem recebe ssao_focalLen em c101)
void* g_gameCombinePs = nullptr;  // multiplica o AO na cena (AOSampler, ColorSampler)
void* g_curVS = nullptr;
void* g_curPS = nullptr;

IDirect3DTexture9* g_linDepth = nullptr;  // so referencia (o jogo e dono)
float g_focal[4] = {};
bool g_haveFocal = false;
bool g_busy = false;
// A troca do AO vale so para a PRIMEIRA textura do estagio 0 depois que o jogo liga o shader de juntar o AO.
// Antes era "enquanto esse shader for o atual": se o jogo ligava a textura do proximo desenho (o brilho dos
// marcadores, por exemplo) antes de trocar de shader, ela virava o nosso AO (quase branco) -> quadrado branco.
bool g_combineArmed = false;

IDirect3DVertexShader9* g_vs = nullptr;
IDirect3DPixelShader9 *g_psAo = nullptr, *g_psBlur = nullptr;
IDirect3DVertexDeclaration9* g_decl = nullptr;
IDirect3DStateBlock9* g_sb = nullptr;
IDirect3DTexture9 *g_texA = nullptr, *g_texB = nullptr;
IDirect3DTexture9* g_white = nullptr;  // modo de conferencia: cena branca, sobra so o AO
UINT g_w = 0, g_h = 0;
bool g_failed = false;
long g_frames = 0;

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

// Procura uma constante ou sampler pelo nome na tabela CTAB do bytecode. E assim que os shaders do jogo sao reconhecidos.
bool CtabHas(const DWORD* code, const char* name) {
    if (!code) return false;
    for (int i = 1; i < 4096; ++i) {
        DWORD tok = code[i];
        if (tok == 0x0000FFFF) break;
        if ((tok & 0xFFFF) != 0xFFFE) continue;
        DWORD len = (tok >> 16) & 0x7FFF;
        if (len >= 7 && code[i + 1] == MAKEFOURCC('C', 'T', 'A', 'B')) {
            const char* base = reinterpret_cast<const char*>(&code[i + 2]);
            DWORD count = *reinterpret_cast<const DWORD*>(base + 12), info = *reinterpret_cast<const DWORD*>(base + 16);
            for (DWORD c = 0; c < count && c < 64; ++c) {
                DWORD off = *reinterpret_cast<const DWORD*>(base + info + c * 20);
                if (off < len * 4 && std::strcmp(base + off, name) == 0) return true;
            }
            return false;
        }
        i += len;
    }
    return false;
}

void Release() {
    if (g_texA) g_texA->Release(), g_texA = nullptr;
    if (g_texB) g_texB->Release(), g_texB = nullptr;
    if (g_sb) g_sb->Release(), g_sb = nullptr;
    g_w = g_h = 0;
}

bool Ensure(IDirect3DDevice9* dev, UINT w, UINT h) {
    if (g_failed) return false;
    if (!g_vs) {
        HRESULT a = dev->CreateVertexShader(reinterpret_cast<const DWORD*>(g_ssaoVs), &g_vs);
        HRESULT b = dev->CreatePixelShader(reinterpret_cast<const DWORD*>(g_ssaoPsAo), &g_psAo);
        HRESULT c = dev->CreatePixelShader(reinterpret_cast<const DWORD*>(g_ssaoPsBlur), &g_psBlur);
        D3DVERTEXELEMENT9 el[] = {{0, 0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0},
                                  {0, 16, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0},
                                  D3DDECL_END()};
        HRESULT d = dev->CreateVertexDeclaration(el, &g_decl);
        if (FAILED(a) || FAILED(b) || FAILED(c) || FAILED(d)) {
            LOG_E("[SSAO] Shaders nao criados (0x%08lX 0x%08lX 0x%08lX 0x%08lX); SSAO desligado", a, b, c, d);
            g_failed = true;
            return false;
        }
    }
    if (g_w == w && g_h == h && g_texA && g_sb) return true;
    Release();
    HRESULT a = dev->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_G16R16F, D3DPOOL_DEFAULT, &g_texA, nullptr);
    HRESULT b = dev->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_G16R16F, D3DPOOL_DEFAULT, &g_texB, nullptr);
    HRESULT c = dev->CreateStateBlock(D3DSBT_ALL, &g_sb);
    if (FAILED(a) || FAILED(b) || FAILED(c)) {
        LOG_E("[SSAO] Alvos %ux%u nao criados (0x%08lX 0x%08lX 0x%08lX); SSAO desligado", w, h, a, b, c);
        Release();
        g_failed = true;
        return false;
    }
    g_w = w;
    g_h = h;
    LOG_I("[SSAO] Alvos criados em %ux%u", w, h);
    return true;
}

void Quad(IDirect3DDevice9* dev, IDirect3DTexture9* target) {
    IDirect3DSurface9* s = nullptr;
    target->GetSurfaceLevel(0, &s);
    dev->SetRenderTarget(0, s);
    if (s) s->Release();
    const float v[4][6] = {{-1, 1, 0, 1, 0, 0}, {1, 1, 0, 1, 1, 0}, {-1, -1, 0, 1, 0, 1}, {1, -1, 0, 1, 1, 1}};
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(v[0]));
}

// Roda as passadas e devolve a textura com o AO (ou nullptr se nao deu).
IDirect3DTexture9* Render(IDirect3DDevice9* dev) {
    if (!g_linDepth || !g_haveFocal) return nullptr;
    D3DSURFACE_DESC d = {};
    if (FAILED(g_linDepth->GetLevelDesc(0, &d)) || !Ensure(dev, d.Width, d.Height)) return nullptr;
    Settings s;
    AcquireSRWLockShared(&g_lock);
    s = g_s;
    ReleaseSRWLockShared(&g_lock);

    IDirect3DSurface9 *rt0 = nullptr, *rt1 = nullptr, *ds = nullptr;
    dev->GetRenderTarget(0, &rt0);
    dev->GetRenderTarget(1, &rt1);
    dev->GetDepthStencilSurface(&ds);
    D3DVIEWPORT9 vp = {};
    dev->GetViewport(&vp);
    g_sb->Capture();

    dev->SetRenderTarget(1, nullptr);
    dev->SetDepthStencilSurface(nullptr);
    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    for (DWORD i = 0; i < 2; ++i) {
        dev->SetSamplerState(i, D3DSAMP_MINFILTER, D3DTEXF_POINT);
        dev->SetSamplerState(i, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        dev->SetSamplerState(i, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        dev->SetSamplerState(i, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(i, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(i, D3DSAMP_SRGBTEXTURE, FALSE);
    }
    dev->SetVertexDeclaration(g_decl);
    dev->SetVertexShader(g_vs);
    float screen[4] = {1.0f / d.Width, 1.0f / d.Height, static_cast<float>(d.Width), static_cast<float>(d.Height)};
    float params[4] = {s.radius, s.intensity, 0.01f, s.maxDistance};
    dev->SetVertexShaderConstantF(0, screen, 1);
    dev->SetPixelShaderConstantF(0, screen, 1);
    dev->SetPixelShaderConstantF(1, g_focal, 1);
    dev->SetPixelShaderConstantF(2, params, 1);

    dev->SetTexture(0, g_linDepth);
    dev->SetPixelShader(g_psAo);
    Quad(dev, g_texA);

    dev->SetPixelShader(g_psBlur);
    float h[4] = {1, 0, 0, 0}, v[4] = {0, 1, s.strength, static_cast<float>(s.debug)};
    dev->SetTexture(1, g_texA);
    dev->SetPixelShaderConstantF(3, h, 1);
    Quad(dev, g_texB);
    dev->SetTexture(1, g_texB);
    dev->SetPixelShaderConstantF(3, v, 1);
    Quad(dev, g_texA);

    g_sb->Apply();
    dev->SetRenderTarget(0, rt0);
    dev->SetRenderTarget(1, rt1);
    dev->SetDepthStencilSurface(ds);
    dev->SetViewport(&vp);  // SetRenderTarget volta o viewport para o alvo inteiro
    if (rt0) rt0->Release();
    if (rt1) rt1->Release();
    if (ds) ds->Release();
    return g_texA;
}

// H_Create* acham os shaders de AO do jogo; H_Set* acompanham qual esta ativo. g_busy ignora as nossas proprias chamadas.
HRESULT STDMETHODCALLTYPE H_CreateVS(IDirect3DDevice9* d, const DWORD* c, void** o) {
    HRESULT hr = o_CreateVS(d, c, o);
    if (SUCCEEDED(hr) && o && *o && CtabHas(c, "ssao_focalLen")) g_gameAoVs = *o;
    return hr;
}
HRESULT STDMETHODCALLTYPE H_CreatePS(IDirect3DDevice9* d, const DWORD* c, void** o) {
    HRESULT hr = o_CreatePS(d, c, o);
    if (SUCCEEDED(hr) && o && *o) {
        if (CtabHas(c, "ssao_focalLen") && CtabHas(c, "depthSampler")) g_gameAoPs = *o;
        if (CtabHas(c, "AOSampler") && CtabHas(c, "ColorSampler")) g_gameCombinePs = *o;
    }
    return hr;
}
HRESULT STDMETHODCALLTYPE H_SetVS(IDirect3DDevice9* d, void* s) {
    if (!g_busy) g_curVS = s;
    return o_SetVS(d, s);
}
HRESULT STDMETHODCALLTYPE H_SetPS(IDirect3DDevice9* d, void* s) {
    if (!g_busy) {
        g_curPS = s;
        g_combineArmed = s && s == g_gameCombinePs;
    }
    return o_SetPS(d, s);
}
// O registro c101 do shader do jogo traz a distancia focal da camera, que o nosso AO precisa.
void TakeFocal(UINT start, const float* data, UINT count) {
    if (data && start <= 101 && start + count > 101) {
        std::memcpy(g_focal, data + (101 - start) * 4, sizeof(g_focal));
        g_haveFocal = g_focal[0] > 0.0f && g_focal[1] > 0.0f;
    }
}
HRESULT STDMETHODCALLTYPE H_SetVSConst(IDirect3DDevice9* d, UINT start, const float* data, UINT count) {
    if (!g_busy && g_curVS && g_curVS == g_gameAoVs) TakeFocal(start, data, count);
    return o_SetVSConst(d, start, data, count);
}
HRESULT STDMETHODCALLTYPE H_SetPSConst(IDirect3DDevice9* d, UINT start, const float* data, UINT count) {
    if (!g_busy && g_curPS && g_curPS == g_gameAoPs) TakeFocal(start, data, count);
    return o_SetPSConst(d, start, data, count);
}
// Dois momentos no estagio 0: no shader de AO do jogo, guarda a profundidade linear; no que junta o AO com a cena, desenha o
// nosso e entrega no lugar.
HRESULT STDMETHODCALLTYPE H_SetTexture(IDirect3DDevice9* d, DWORD stage, IDirect3DBaseTexture9* t) {
    if (g_busy || stage != 0 || !t) return o_SetTexture(d, stage, t);
    if (g_curPS && g_curPS == g_gameAoPs) {
        g_linDepth = static_cast<IDirect3DTexture9*>(t);
    } else if (g_combineArmed && g_curPS == g_gameCombinePs && g_s.enabled) {
        g_combineArmed = false;
        g_busy = true;
        IDirect3DTexture9* ao = Render(d);
        g_busy = false;
        if (ao) {
            if (++g_frames == 1) LOG_I("[SSAO] AO proprio aplicado no lugar do AO do jogo (foco %.3f %.3f %.3f %.3f)", g_focal[0], g_focal[1], g_focal[2], g_focal[3]);
            if (g_s.debug) {
                if (!g_white && SUCCEEDED(d->CreateTexture(1, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_white, nullptr))) {
                    D3DLOCKED_RECT lr;
                    if (SUCCEEDED(g_white->LockRect(0, &lr, nullptr, 0))) {
                        *static_cast<DWORD*>(lr.pBits) = 0xFFFFFFFF;
                        g_white->UnlockRect(0);
                    }
                }
                if (g_white) o_SetTexture(d, 1, g_white);
            }
            return o_SetTexture(d, stage, ao);
        }
    }
    return o_SetTexture(d, stage, t);
}

}  // namespace

void Configure(const Settings& s) { g_s = s; }

bool Reload(const Settings& s) {
    AcquireSRWLockExclusive(&g_lock);
    g_s = s;
    ReleaseSRWLockExclusive(&g_lock);
    LOG_I("[SSAO] Valores do ini aplicados ao vivo: %s, forca %.2f, intensidade %.2f, raio %.2f m", s.enabled ? "ligado" : "desligado",
          s.strength, s.intensity, s.radius);
    return true;
}

void OnDeviceCreated(IDirect3DDevice9* dev) {
#define P(i, h, o) PatchVtable(dev, i, reinterpret_cast<void*>(&h), reinterpret_cast<void**>(&o))
    bool ok = P(91, H_CreateVS, o_CreateVS) && P(92, H_SetVS, o_SetVS) && P(94, H_SetVSConst, o_SetVSConst) &&
              P(106, H_CreatePS, o_CreatePS) && P(107, H_SetPS, o_SetPS) && P(109, H_SetPSConst, o_SetPSConst) &&
              P(65, H_SetTexture, o_SetTexture);
#undef P
    LOG_I("[SSAO] Desvios: %s (%s)", ok ? "ok" : "FALHOU", g_s.enabled ? "ligado" : "desligado pelo ini");
}

void OnReset() {
    Release();
    g_linDepth = nullptr;
}

}  // namespace ssao
}  // namespace sr2fix
