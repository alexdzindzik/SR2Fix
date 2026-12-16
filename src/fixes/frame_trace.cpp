#include "fixes/frame_trace.h"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "core/log.h"

namespace sr2fix {
namespace frame_trace {
namespace {

std::wstring g_req, g_out, g_dump;
FILE* g_f = nullptr;  // aberto so durante o quadro gravado
unsigned g_frame = 0;
int g_lines = 0;
long g_draws = 0;  // draws desde a ultima linha

std::map<void*, std::string> g_shaders;   // shader -> "VS12 [nomes]"
std::map<void*, std::string> g_targets;   // textura/superficie de alvo -> "T3 2560x1440 fmt"
int g_vsN = 0, g_psN = 0, g_tN = 0;
SRWLOCK g_lock = SRWLOCK_INIT;

typedef HRESULT(STDMETHODCALLTYPE* CreateTextureFn)(IDirect3DDevice9*, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL,
                                                     IDirect3DTexture9**, HANDLE*);
typedef HRESULT(STDMETHODCALLTYPE* CreateSurfFn)(IDirect3DDevice9*, UINT, UINT, D3DFORMAT, D3DMULTISAMPLE_TYPE, DWORD,
                                                  BOOL, IDirect3DSurface9**, HANDLE*);
typedef HRESULT(STDMETHODCALLTYPE* SetRTFn)(IDirect3DDevice9*, DWORD, IDirect3DSurface9*);
typedef HRESULT(STDMETHODCALLTYPE* SetDSFn)(IDirect3DDevice9*, IDirect3DSurface9*);
typedef HRESULT(STDMETHODCALLTYPE* ClearFn)(IDirect3DDevice9*, DWORD, const D3DRECT*, DWORD, D3DCOLOR, float, DWORD);
typedef HRESULT(STDMETHODCALLTYPE* SetTextureFn)(IDirect3DDevice9*, DWORD, IDirect3DBaseTexture9*);
typedef HRESULT(STDMETHODCALLTYPE* CreateShaderFn)(IDirect3DDevice9*, const DWORD*, void**);
typedef HRESULT(STDMETHODCALLTYPE* SetShaderFn)(IDirect3DDevice9*, void*);
typedef HRESULT(STDMETHODCALLTYPE* DrawPFn)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT);
typedef HRESULT(STDMETHODCALLTYPE* DrawIPFn)(IDirect3DDevice9*, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT);
typedef HRESULT(STDMETHODCALLTYPE* DrawPUPFn)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, const void*, UINT);
typedef HRESULT(STDMETHODCALLTYPE* DrawIPUPFn)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT, UINT, const void*, D3DFORMAT,
                                                const void*, UINT);
typedef HRESULT(STDMETHODCALLTYPE* StretchFn)(IDirect3DDevice9*, IDirect3DSurface9*, const RECT*, IDirect3DSurface9*,
                                               const RECT*, D3DTEXTUREFILTERTYPE);
CreateTextureFn o_CreateTexture;
CreateSurfFn o_CreateRT, o_CreateDS;
SetRTFn o_SetRT;
SetDSFn o_SetDS;
ClearFn o_Clear;
SetTextureFn o_SetTexture;
CreateShaderFn o_CreateVS, o_CreatePS;
SetShaderFn o_SetVS, o_SetPS;
DrawPFn o_DrawP;
DrawIPFn o_DrawIP;
DrawPUPFn o_DrawPUP;
DrawIPUPFn o_DrawIPUP;
StretchFn o_Stretch;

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

// Nomes das constantes do shader (tabela CTAB do bytecode), para saber o que cada shader faz.
std::string CtabNames(const DWORD* code) {
    std::string names;
    if (!code) return names;
    for (int i = 1; i < 4096; ++i) {
        DWORD tok = code[i];
        if (tok == 0x0000FFFF) break;
        if ((tok & 0xFFFF) != 0xFFFE) continue;  // comentario
        DWORD len = (tok >> 16) & 0x7FFF;
        if (len >= 7 && code[i + 1] == MAKEFOURCC('C', 'T', 'A', 'B')) {
            const uint8_t* base = reinterpret_cast<const uint8_t*>(&code[i + 2]);
            DWORD count = *reinterpret_cast<const DWORD*>(base + 12), info = *reinterpret_cast<const DWORD*>(base + 16);
            for (DWORD c = 0; c < count && c < 24; ++c) {
                DWORD nameOff = *reinterpret_cast<const DWORD*>(base + info + c * 20);
                if (nameOff >= len * 4) break;
                names += names.empty() ? "" : ",";
                names += reinterpret_cast<const char*>(base + nameOff);
            }
            break;
        }
        i += len;
    }
    return names;
}

void Line(const char* fmt, ...) {
    if (!g_f || g_lines > 6000) return;
    if (g_draws) {
        fprintf(g_f, "    ... %ld draw(s)\n", g_draws);
        g_draws = 0;
        ++g_lines;
    }
    va_list a;
    va_start(a, fmt);
    vfprintf(g_f, fmt, a);
    va_end(a);
    fputc('\n', g_f);
    ++g_lines;
}

std::string Name(void* p) {
    if (!p) return "null";
    AcquireSRWLockShared(&g_lock);
    auto it = g_targets.find(p);
    std::string s = it != g_targets.end() ? it->second : "";
    if (s.empty()) {
        auto sh = g_shaders.find(p);
        if (sh != g_shaders.end()) s = sh->second;
    }
    ReleaseSRWLockShared(&g_lock);
    if (s.empty()) {
        char b[32];
        sprintf_s(b, "%p", p);
        s = b;
    }
    return s;
}

void AddTarget(void* p, const char* kind, UINT w, UINT h, D3DFORMAT f, int ms) {
    char b[96];
    AcquireSRWLockExclusive(&g_lock);
    sprintf_s(b, "%s%d %ux%u fmt %d%s", kind, ++g_tN, w, h, static_cast<int>(f), ms ? " MSAA" : "");
    g_targets[p] = b;
    ReleaseSRWLockExclusive(&g_lock);
}

HRESULT STDMETHODCALLTYPE H_CreateTexture(IDirect3DDevice9* d, UINT w, UINT h, UINT lv, DWORD usage, D3DFORMAT f,
                                          D3DPOOL pool, IDirect3DTexture9** out, HANDLE* sh) {
    HRESULT hr = o_CreateTexture(d, w, h, lv, usage, f, pool, out, sh);
    if (SUCCEEDED(hr) && out && *out && (usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL))) {
        AddTarget(*out, (usage & D3DUSAGE_DEPTHSTENCIL) ? "DT" : "RT", w, h, f, 0);
        IDirect3DSurface9* s = nullptr;
        if (SUCCEEDED((*out)->GetSurfaceLevel(0, &s)) && s) {
            std::string n = Name(*out) + ".s0";
            AcquireSRWLockExclusive(&g_lock);
            g_targets[s] = n;
            ReleaseSRWLockExclusive(&g_lock);
            s->Release();
        }
    }
    return hr;
}
HRESULT STDMETHODCALLTYPE H_CreateRT(IDirect3DDevice9* d, UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE ms, DWORD q,
                                     BOOL l, IDirect3DSurface9** out, HANDLE* sh) {
    HRESULT hr = o_CreateRT(d, w, h, f, ms, q, l, out, sh);
    if (SUCCEEDED(hr) && out && *out) AddTarget(*out, "RS", w, h, f, ms);
    return hr;
}
HRESULT STDMETHODCALLTYPE H_CreateDS(IDirect3DDevice9* d, UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE ms, DWORD q,
                                     BOOL l, IDirect3DSurface9** out, HANDLE* sh) {
    HRESULT hr = o_CreateDS(d, w, h, f, ms, q, l, out, sh);
    if (SUCCEEDED(hr) && out && *out) AddTarget(*out, "DS", w, h, f, ms);
    return hr;
}
HRESULT STDMETHODCALLTYPE H_SetRT(IDirect3DDevice9* d, DWORD i, IDirect3DSurface9* s) {
    if (g_f) {
        std::string n = Name(s);
        if (s && n.find(' ') == std::string::npos) {  // backbuffer ou desconhecida
            D3DSURFACE_DESC desc = {};
            s->GetDesc(&desc);
            char b[64];
            sprintf_s(b, " (%ux%u fmt %d)", desc.Width, desc.Height, desc.Format);
            n += b;
        }
        Line("SetRenderTarget %lu = %s", i, n.c_str());
    }
    return o_SetRT(d, i, s);
}
HRESULT STDMETHODCALLTYPE H_SetDS(IDirect3DDevice9* d, IDirect3DSurface9* s) {
    if (g_f) Line("SetDepthStencil = %s", Name(s).c_str());
    return o_SetDS(d, s);
}
HRESULT STDMETHODCALLTYPE H_Clear(IDirect3DDevice9* d, DWORD n, const D3DRECT* r, DWORD fl, D3DCOLOR c, float z, DWORD s) {
    if (g_f) Line("Clear flags %lu cor %08lX z %.2f", fl, c, z);
    return o_Clear(d, n, r, fl, c, z, s);
}
HRESULT STDMETHODCALLTYPE H_SetTexture(IDirect3DDevice9* d, DWORD st, IDirect3DBaseTexture9* t) {
    if (g_f && t) {
        AcquireSRWLockShared(&g_lock);
        bool target = g_targets.count(t) != 0;
        ReleaseSRWLockShared(&g_lock);
        if (target) Line("  SetTexture %lu = %s", st, Name(t).c_str());
    }
    return o_SetTexture(d, st, t);
}
HRESULT AddShader(CreateShaderFn o, IDirect3DDevice9* d, const DWORD* code, void** out, bool vs) {
    HRESULT hr = o(d, code, out);
    if (SUCCEEDED(hr) && out && *out) {
        char b[24];
        AcquireSRWLockExclusive(&g_lock);
        sprintf_s(b, "%s%d", vs ? "VS" : "PS", vs ? ++g_vsN : ++g_psN);
        ReleaseSRWLockExclusive(&g_lock);
        std::string n = std::string(b) + " [" + CtabNames(code) + "]";
        if (n.size() > 220) n = n.substr(0, 220) + "...]";
        AcquireSRWLockExclusive(&g_lock);
        g_shaders[*out] = n;
        ReleaseSRWLockExclusive(&g_lock);
        // Shaders de profundidade/AO do jogo: grava o bytecode para estudo (sr2fix_dump\).
        if (n.find("ssao_") != std::string::npos || n.find("AOSampler") != std::string::npos ||
            n.find("epthSampler") != std::string::npos) {
            size_t len = 1;
            while (len < 65536 && code[len] != 0x0000FFFF) ++len;
            CreateDirectoryW(g_dump.c_str(), nullptr);
            std::wstring f = g_dump + L"\\" + std::wstring(b, b + strlen(b)) + L".bin";
            FILE* fo = nullptr;
            if (!_wfopen_s(&fo, f.c_str(), L"wb") && fo) {
                fwrite(code, 4, len + 1, fo);
                fclose(fo);
            }
        }
    }
    return hr;
}
HRESULT STDMETHODCALLTYPE H_CreateVS(IDirect3DDevice9* d, const DWORD* c, void** o) { return AddShader(o_CreateVS, d, c, o, true); }
HRESULT STDMETHODCALLTYPE H_CreatePS(IDirect3DDevice9* d, const DWORD* c, void** o) { return AddShader(o_CreatePS, d, c, o, false); }
void* g_lastVS = nullptr;
void* g_lastPS = nullptr;
HRESULT STDMETHODCALLTYPE H_SetVS(IDirect3DDevice9* d, void* s) {
    if (g_f && s != g_lastVS) Line("  VS = %s", Name(s).c_str());
    g_lastVS = s;
    return o_SetVS(d, s);
}
HRESULT STDMETHODCALLTYPE H_SetPS(IDirect3DDevice9* d, void* s) {
    if (g_f && s != g_lastPS) Line("  PS = %s", Name(s).c_str());
    g_lastPS = s;
    return o_SetPS(d, s);
}
HRESULT STDMETHODCALLTYPE H_DrawP(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT a, UINT b) {
    ++g_draws;
    return o_DrawP(d, t, a, b);
}
HRESULT STDMETHODCALLTYPE H_DrawIP(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, INT a, UINT b, UINT c, UINT e, UINT f) {
    ++g_draws;
    return o_DrawIP(d, t, a, b, c, e, f);
}
HRESULT STDMETHODCALLTYPE H_DrawPUP(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT a, const void* b, UINT c) {
    ++g_draws;
    return o_DrawPUP(d, t, a, b, c);
}
HRESULT STDMETHODCALLTYPE H_DrawIPUP(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT a, UINT b, UINT c, const void* e,
                                     D3DFORMAT f, const void* g, UINT h) {
    ++g_draws;
    return o_DrawIPUP(d, t, a, b, c, e, f, g, h);
}
HRESULT STDMETHODCALLTYPE H_Stretch(IDirect3DDevice9* d, IDirect3DSurface9* s, const RECT* a, IDirect3DSurface9* t,
                                    const RECT* b, D3DTEXTUREFILTERTYPE f) {
    if (g_f) Line("StretchRect %s -> %s", Name(s).c_str(), Name(t).c_str());
    return o_Stretch(d, s, a, t, b, f);
}

}  // namespace

void Configure(const std::wstring& gameDir) {
    g_req = gameDir + L"\\sr2fix_trace.req";
    g_out = gameDir + L"\\sr2fix_trace.txt";
    g_dump = gameDir + L"\\sr2fix_dump";
}

void OnDeviceCreated(IDirect3DDevice9* dev) {
#define P(i, h, o) PatchVtable(dev, i, reinterpret_cast<void*>(&h), reinterpret_cast<void**>(&o))
    P(23, H_CreateTexture, o_CreateTexture);
    P(28, H_CreateRT, o_CreateRT);
    P(29, H_CreateDS, o_CreateDS);
    P(34, H_Stretch, o_Stretch);
    P(37, H_SetRT, o_SetRT);
    P(39, H_SetDS, o_SetDS);
    P(43, H_Clear, o_Clear);
    P(65, H_SetTexture, o_SetTexture);
    P(81, H_DrawP, o_DrawP);
    P(82, H_DrawIP, o_DrawIP);
    P(83, H_DrawPUP, o_DrawPUP);
    P(84, H_DrawIPUP, o_DrawIPUP);
    P(91, H_CreateVS, o_CreateVS);
    P(92, H_SetVS, o_SetVS);
    P(106, H_CreatePS, o_CreatePS);
    P(107, H_SetPS, o_SetPS);
#undef P
    LOG_I("[Trace] Diagnostico de quadro pronto (crie sr2fix_trace.req para gravar um quadro)");
}

void OnPresent() {
    if (g_f) {
        Line("Present");
        fclose(g_f);
        g_f = nullptr;
        LOG_I("[Trace] Quadro gravado em sr2fix_trace.txt (%d linhas)", g_lines);
        return;
    }
    if (++g_frame % 15) return;
    if (GetFileAttributesW(g_req.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    DeleteFileW(g_req.c_str());
    if (_wfopen_s(&g_f, g_out.c_str(), L"w") || !g_f) g_f = nullptr;
    g_lines = 0;
    g_draws = 0;
    g_lastVS = g_lastPS = nullptr;
}

}  // namespace frame_trace
}  // namespace sr2fix
