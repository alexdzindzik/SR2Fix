#include "fixes/post_fx.h"

#include <windows.h>

#include <cstring>

#include "core/log.h"
#include "core/patch.h"
#include "shaders/bloom_composite.h"

namespace sr2fix {
namespace post_fx {
namespace {

Settings g_s;
volatile LONG g_noBlur = 0;
volatile LONG g_noBars = 0;
uint8_t* g_blurOption = nullptr;  // opcao "Blur" do jogo
void* volatile g_origBars = nullptr;

const int kCreatePixelShader = 106, kSetPixelShader = 107;
const UINT kStrengthConst = 221;  // c221, longe das constantes do jogo (c220 e da borda suave)
typedef HRESULT(STDMETHODCALLTYPE* CreatePsFn)(IDirect3DDevice9*, const DWORD*, IDirect3DPixelShader9**);
typedef HRESULT(STDMETHODCALLTYPE* SetPsFn)(IDirect3DDevice9*, IDirect3DPixelShader9*);
CreatePsFn o_CreatePs = nullptr;
SetPsFn o_SetPs = nullptr;
IDirect3DPixelShader9* g_gameComposite = nullptr;  // so comparacao de ponteiro
IDirect3DPixelShader9* g_composite = nullptr;      // o nosso
volatile LONG g_bloomLogged = 0;

// Entra no lugar do cmp do jogo: devolve ZF=1 (pula o blur) com Blur=0; senao, a mesma comparacao. So mexe em eax e o
// devolve, porque o codigo em volta nao espera uma chamada aqui.
__declspec(naked) void BlurTest() {
    __asm {
        cmp g_noBlur, 0
        jne skip
        push eax
        mov eax, g_blurOption
        cmp byte ptr [eax], 0
        pop eax
        ret
    skip:
        cmp esp, esp
        ret
    }
}

// Faixas escondidas: volta sem desenhar.
__declspec(naked) void BarsHook() {
    __asm {
        cmp g_noBars, 0
        jne skip
        jmp g_origBars
    skip:
        ret
    }
}

// Reconhece pelo bytecode o shader que soma o bloom na cena e cria o nosso, igual mas com a forca numa constante.
HRESULT STDMETHODCALLTYPE H_CreatePs(IDirect3DDevice9* d, const DWORD* fn, IDirect3DPixelShader9** out) {
    HRESULT hr = o_CreatePs(d, fn, out);
    if (FAILED(hr) || !out || !*out || !IsGameComposite(reinterpret_cast<const uint32_t*>(fn))) return hr;
    if (!g_composite && FAILED(o_CreatePs(d, reinterpret_cast<const DWORD*>(g_bloomComposite), &g_composite))) {
        g_composite = nullptr;
        LOG_W("[PostFX] A placa recusou o shader do bloom; BloomStrength sem efeito");
        return hr;
    }
    g_gameComposite = *out;
    LOG_I("[PostFX] Composicao do bloom reconhecida; forca %d%%", g_s.bloomStrength);
    return hr;
}

// Com a forca abaixo de 100, o nosso shader entra no lugar do shader do jogo.
HRESULT STDMETHODCALLTYPE H_SetPs(IDirect3DDevice9* d, IDirect3DPixelShader9* ps) {
    int strength = g_s.bloomStrength;
    if (ps && ps == g_gameComposite && g_composite && strength < 100) {
        HRESULT hr = o_SetPs(d, g_composite);
        if (SUCCEEDED(hr)) {
            const float c[4] = {strength / 100.0f, 0, 0, 0};
            d->SetPixelShaderConstantF(kStrengthConst, c, 1);
            if (!InterlockedExchange(&g_bloomLogged, 1)) LOG_I("[PostFX] Bloom em uso com forca %d%%", strength);
            return hr;
        }
    }
    return o_SetPs(d, ps);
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

void StartBlur() {
    uintptr_t at = patch::FindUnique("PostFX", "teste da opcao Blur", kBlurPattern, kBlurMask, sizeof(kBlurPattern));
    if (!at) {
        LOG_W("[PostFX] Passe de blur nao encontrado; Blur sem efeito");
        return;
    }
    std::memcpy(&g_blurOption, reinterpret_cast<const void*>(at + kBlurOperand), sizeof(g_blurOption));
    uint8_t code[kBlurCmpLen] = {0xE8, 0, 0, 0, 0, 0x90, 0x90};  // call BlurTest / nop / nop
    int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&BlurTest) - (at + 5));
    std::memcpy(code + 1, &rel, sizeof(rel));
    if (!patch::Write("PostFX", "Opcao Blur", at, code, sizeof(code))) return;
    LOG_I("[PostFX] Blur: %s; opcao Blur do menu do jogo agora: %s", g_noBlur ? "desligado pelo fix" : "como no jogo",
          *g_blurOption ? "ligada" : "desligada");
}

void StartBars() {
    uintptr_t fn = patch::FindUnique("Cutscene", "desenho das faixas pretas", kBarsPattern, kBarsMask, sizeof(kBarsPattern));
    if (!fn) {
        LOG_W("[Cutscene] Desenho das faixas pretas nao encontrado; Letterbox sem efeito");
        return;
    }
    if (!patch::Detour("Cutscene", "Faixas pretas", fn, kBarsPrologue, reinterpret_cast<void*>(&BarsHook), &g_origBars)) {
        LOG_W("[Cutscene] Nao foi possivel desviar o desenho das faixas em 0x%08X", static_cast<unsigned>(fn));
        return;
    }
    LOG_I("[Cutscene] Faixas pretas: %s", g_noBars ? "escondidas" : "como no jogo");
}

}  // namespace

void Configure(const Settings& s) {
    g_s = s;
    InterlockedExchange(&g_noBlur, s.blur ? 0 : 1);
    InterlockedExchange(&g_noBars, s.letterbox ? 0 : 1);
}

void Reload(const Settings& s) {
    Configure(s);
    InterlockedExchange(&g_bloomLogged, 0);
    LOG_I("[PostFX] Ini: blur %s, bloom %d%%, faixas das cutscenes %s", s.blur ? "do jogo" : "desligado", s.bloomStrength,
          s.letterbox ? "do jogo" : "escondidas");
}

void Start() {
    StartBlur();
    StartBars();
}

void OnDeviceCreated(IDirect3DDevice9* dev) {
    bool ok = PatchVtable(dev, kCreatePixelShader, reinterpret_cast<void*>(&H_CreatePs), reinterpret_cast<void**>(&o_CreatePs)) &&
              PatchVtable(dev, kSetPixelShader, reinterpret_cast<void*>(&H_SetPs), reinterpret_cast<void**>(&o_SetPs));
    LOG_I("[PostFX] Desvios do bloom: %s (%d%%)", ok ? "ok" : "FALHOU", g_s.bloomStrength);
}

}  // namespace post_fx
}  // namespace sr2fix
