#include "fixes/font_hd.h"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <map>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/log.h"
#include "fixes/overlay.h"
#include "fixes/ui_lang.h"
#include "fixes/font_hd_math.h"
#include "fixes/toggle_rules.h"

namespace sr2fix {
namespace font_hd {
namespace {

const int kCreateTexture = 23, kUpdateTexture = 31, kSetTexture = 65;
typedef HRESULT(STDMETHODCALLTYPE* CreateTextureFn)(IDirect3DDevice9*, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL,
                                                    IDirect3DTexture9**, HANDLE*);
typedef HRESULT(STDMETHODCALLTYPE* UpdateTextureFn)(IDirect3DDevice9*, IDirect3DBaseTexture9*, IDirect3DBaseTexture9*);
typedef HRESULT(STDMETHODCALLTYPE* SetTextureFn)(IDirect3DDevice9*, DWORD, IDirect3DBaseTexture9*);
CreateTextureFn o_CreateTexture = nullptr;
UpdateTextureFn o_UpdateTexture = nullptr;
SetTextureFn o_SetTexture = nullptr;

struct Entry {
    FileHeader h;
    std::wstring path;
    std::string name;
};

// Estado de uma textura do jogo com tamanho e formato de fonte.
struct Cand {
    int state = 0;      // 0 = ainda nao lida, 1 = nao e fonte refeita (ou ilegivel), 2 = fonte reconhecida
    int tries = 0;      // leituras com o nivel 0 ainda vazio
    IDirect3DTexture9* hd = nullptr;  // so referencia (o cache e dono)
    D3DPOOL pool = D3DPOOL_MANAGED;
};

Settings g_s;
std::wstring g_dir;
std::vector<Entry> g_entries;
SRWLOCK g_lock = SRWLOCK_INIT;
std::unordered_map<IDirect3DBaseTexture9*, Cand> g_cands;
std::map<std::pair<uint64_t, uint32_t>, IDirect3DTexture9*> g_hdCache;  // (hash, escala) -> textura HD
bool g_iniOn = true;          // SharpFonts do ini (a tecla muda so g_on)
volatile bool g_on = true;  // tecla F5 (vale so com enabled)
bool g_keyDown = false;
ULONGLONG g_lastPoll = 0;
long g_logBudget = 60;
unsigned long long g_vaMb = 2048;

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

bool Budget() { return InterlockedDecrement(&g_logBudget) >= 0; }

bool GameFocused() {
    DWORD pid = 0;
    HWND w = GetForegroundWindow();
    return w && GetWindowThreadProcessId(w, &pid) && pid == GetCurrentProcessId();
}

const char* FmtName(D3DFORMAT f) {
    if (f == static_cast<D3DFORMAT>(MAKEFOURCC('D', 'X', 'T', '3'))) return "DXT3";
    if (f == static_cast<D3DFORMAT>(MAKEFOURCC('D', 'X', 'T', '5'))) return "DXT5";
    return "?";
}

const char* PoolName(D3DPOOL p) {
    switch (p) {
        case D3DPOOL_DEFAULT: return "DEFAULT";
        case D3DPOOL_MANAGED: return "MANAGED";
        case D3DPOOL_SYSTEMMEM: return "SYSTEMMEM";
        default: return "SCRATCH";
    }
}

bool IsFontShape(UINT w, UINT h, D3DFORMAT f) {
    for (const Entry& e : g_entries)
        if (e.h.srcW == w && e.h.srcH == h && FourCC(e.h.srcFourCC) == static_cast<uint32_t>(f)) return true;
    return false;
}

void LoadEntries() {
    g_entries.clear();
    std::wstring folder = g_dir + L"\\sr2fix_files\\fonts_hd";
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW((folder + L"\\*.sr2font").c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) {
        LOG_W("[Fontes] Nenhuma fonte refeita em sr2fix_files\\fonts_hd (rode tools\\font_hd.py); fontes do jogo");
        return;
    }
    int bad = 0;
    do {
        std::wstring path = folder + L"\\" + fd.cFileName;
        FILE* fp = nullptr;
        _wfopen_s(&fp, path.c_str(), L"rb");
        if (!fp) continue;
        Entry e;
        bool ok = std::fread(&e.h, sizeof(e.h), 1, fp) == 1;
        std::fclose(fp);
        uint64_t size = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
        if (!ok || !ValidHeader(e.h, size)) {
            ++bad;
            continue;
        }
        e.path = path;
        char n[MAX_PATH] = {};
        WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, n, MAX_PATH, nullptr, nullptr);
        e.name = n;
        g_entries.push_back(e);
    } while (FindNextFileW(f, &fd));
    FindClose(f);
    LOG_I("[Fontes] %u fontes refeitas lidas de sr2fix_files\\fonts_hd%s", static_cast<unsigned>(g_entries.size()),
          bad ? " (algumas recusadas: cabecalho ou tamanho errado)" : "");
}

unsigned BackbufferHeight(IDirect3DDevice9* dev) {
    IDirect3DSwapChain9* sc = nullptr;
    D3DPRESENT_PARAMETERS pp = {};
    unsigned h = 0;
    if (SUCCEEDED(dev->GetSwapChain(0, &sc)) && sc) {
        if (SUCCEEDED(sc->GetPresentParameters(&pp))) h = pp.BackBufferHeight;
        sc->Release();
    }
    return h;
}

// Cria (uma vez por fonte e escala) a textura HD a partir do arquivo. MANAGED: sobrevive ao Reset.
IDirect3DTexture9* LoadHd(IDirect3DDevice9* dev, const Entry& e) {
    auto key = std::make_pair(e.h.srcHash, e.h.scale);
    auto it = g_hdCache.find(key);
    if (it != g_hdCache.end()) return it->second;
    g_hdCache[key] = nullptr;  // falhou uma vez: nao tenta de novo
    FILE* fp = nullptr;
    _wfopen_s(&fp, e.path.c_str(), L"rb");
    if (!fp) return nullptr;
    std::vector<uint8_t> data;
    std::fseek(fp, 0, SEEK_END);
    long size = std::ftell(fp);
    std::fseek(fp, 0, SEEK_SET);
    if (size > 0) {
        data.resize(static_cast<size_t>(size));
        if (std::fread(data.data(), 1, data.size(), fp) != data.size()) data.clear();
    }
    std::fclose(fp);
    if (data.size() < sizeof(FileHeader) || !ValidHeader(*reinterpret_cast<const FileHeader*>(data.data()), data.size())) {
        LOG_W("[Fontes] %s mudou ou esta corrompido; fica a fonte do jogo", e.name.c_str());
        return nullptr;
    }
    IDirect3DTexture9* t = nullptr;
    HRESULT hr = o_CreateTexture(dev, e.h.w, e.h.h, e.h.levels, 0, static_cast<D3DFORMAT>(MAKEFOURCC('D', 'X', 'T', '5')),
                                 D3DPOOL_MANAGED, &t, nullptr);
    if (FAILED(hr) || !t) {
        LOG_W("[Fontes] Textura HD %ux%u nao criada (0x%08lX); fica a fonte do jogo", e.h.w, e.h.h, hr);
        return nullptr;
    }
    size_t off = sizeof(FileHeader);
    UINT w = e.h.w, h = e.h.h;
    for (UINT lv = 0; lv < e.h.levels; ++lv) {
        D3DLOCKED_RECT lr;
        if (FAILED(t->LockRect(lv, &lr, nullptr, 0))) {
            t->Release();
            LOG_W("[Fontes] Textura HD nao travou para escrita; fica a fonte do jogo");
            return nullptr;
        }
        UINT rowBytes = ((w + 3) / 4) * 16, rows = (h + 3) / 4;
        for (UINT r = 0; r < rows; ++r)
            std::memcpy(static_cast<uint8_t*>(lr.pBits) + static_cast<size_t>(r) * lr.Pitch, &data[off + static_cast<size_t>(r) * rowBytes], rowBytes);
        t->UnlockRect(lv);
        off += static_cast<size_t>(rowBytes) * rows;
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
    }
    g_hdCache[key] = t;
    LOG_I("[Fontes] %s carregada: %ux%u DXT5, %u niveis", e.name.c_str(), e.h.w, e.h.h, e.h.levels);
    return t;
}

// Le o nivel 0 da textura do jogo (so leitura) e procura a fonte refeita com o mesmo conteudo.
void Identify(IDirect3DDevice9* dev, IDirect3DBaseTexture9* base, Cand& c) {
    if (base->GetType() != D3DRTYPE_TEXTURE) { c.state = 1; return; }
    IDirect3DTexture9* tex = static_cast<IDirect3DTexture9*>(base);
    D3DSURFACE_DESC d;
    if (FAILED(tex->GetLevelDesc(0, &d))) { c.state = 1; return; }
    if (d.Pool == D3DPOOL_DEFAULT) {
        c.state = 1;
        if (Budget()) LOG_I("[Fontes] Textura %ux%u %s no pool DEFAULT sem copia vista: nao da para ler", d.Width, d.Height, FmtName(d.Format));
        return;
    }
    D3DLOCKED_RECT lr;
    if (FAILED(tex->LockRect(0, &lr, nullptr, D3DLOCK_READONLY))) {
        c.state = 1;
        if (Budget()) LOG_I("[Fontes] Textura %ux%u %s nao travou para leitura", d.Width, d.Height, FmtName(d.Format));
        return;
    }
    UINT rowBytes = ((d.Width + 3) / 4) * 16, rows = (d.Height + 3) / 4;
    uint64_t h = 0xcbf29ce484222325ull;
    bool any = false;
    for (UINT r = 0; r < rows; ++r) {
        const uint8_t* p = static_cast<const uint8_t*>(lr.pBits) + static_cast<size_t>(r) * lr.Pitch;
        for (UINT i = 0; i < rowBytes; ++i) {
            any |= p[i] != 0;
            h = (h ^ p[i]) * 0x100000001b3ull;
        }
    }
    tex->UnlockRect(0);
    if (!any) {  // ainda nao preenchida: tenta de novo nas proximas vezes
        if (++c.tries > 600) c.state = 1;
        return;
    }
    unsigned bbH = BackbufferHeight(dev);
    int scale = AutoScale(g_s.scale, bbH, g_vaMb);
    const Entry* best = nullptr;
    for (const Entry& e : g_entries) {
        if (e.h.srcHash != h || e.h.srcW != d.Width || e.h.srcH != d.Height) continue;
        if (!best || static_cast<int>(e.h.scale) == scale) best = &e;
    }
    if (!best) {
        c.state = 1;
        if (Budget()) LOG_I("[Fontes] Textura %ux%u %s (%s) com hash %016llx: nao e fonte refeita", d.Width, d.Height,
                            FmtName(d.Format), PoolName(d.Pool), static_cast<unsigned long long>(h));
        return;
    }
    c.state = 2;
    if (!g_s.enabled) {
        if (Budget()) LOG_I("[Fontes] Diagnostico: %s bate com a textura %ux%u (%s); troca desligada (SharpFonts=0)",
                            best->name.c_str(), d.Width, d.Height, PoolName(d.Pool));
        return;
    }
    c.hd = LoadHd(dev, *best);
    if (c.hd && Budget())
        LOG_I("[Fontes] %s reconhecida (textura %ux%u %s, tela de %u linhas, escala %u)", best->name.c_str(), d.Width,
              d.Height, PoolName(d.Pool), bbH, best->h.scale);
}

// So anota as texturas com formato de fonte. O conteudo ainda nao existe aqui; a identificacao fica para o primeiro uso.
HRESULT STDMETHODCALLTYPE H_CreateTexture(IDirect3DDevice9* dev, UINT w, UINT h, UINT lv, DWORD usage, D3DFORMAT f,
                                          D3DPOOL pool, IDirect3DTexture9** out, HANDLE* sh) {
    HRESULT hr = o_CreateTexture(dev, w, h, lv, usage, f, pool, out, sh);
    if (SUCCEEDED(hr) && out && *out) {
        bool shape = IsFontShape(w, h, f);
        AcquireSRWLockExclusive(&g_lock);
        g_cands.erase(*out);  // endereco reaproveitado de uma textura liberada
        if (shape) {
            Cand c;
            c.pool = pool;
            g_cands[*out] = c;
        }
        ReleaseSRWLockExclusive(&g_lock);
        if (shape && g_s.diag && Budget())
            LOG_I("[Fontes] Diagnostico: jogo criou %ux%u %s, %u niveis, uso 0x%lX, pool %s", w, h, FmtName(f), lv, usage, PoolName(pool));
    }
    return hr;
}

// Textura no pool DEFAULT nao pode ser lida: identifica pela copia em memoria (src) e repassa o resultado para dst.
HRESULT STDMETHODCALLTYPE H_UpdateTexture(IDirect3DDevice9* dev, IDirect3DBaseTexture9* src, IDirect3DBaseTexture9* dst) {
    HRESULT hr = o_UpdateTexture(dev, src, dst);
    if (SUCCEEDED(hr) && src && dst) {
        AcquireSRWLockExclusive(&g_lock);
        auto it = g_cands.find(src);
        if (it != g_cands.end()) {
            if (it->second.state == 0) Identify(dev, src, it->second);
            Cand c = it->second;
            c.pool = D3DPOOL_DEFAULT;
            g_cands[dst] = c;  // a copia na placa recebe o mesmo resultado
            if (g_s.diag && Budget()) LOG_I("[Fontes] Diagnostico: UpdateTexture de textura de fonte (estado %d)", c.state);
        }
        ReleaseSRWLockExclusive(&g_lock);
    }
    return hr;
}

// Troca a fonte do jogo pela nossa na hora de desenhar. Chamado milhares de vezes por quadro: lock de leitura no caminho
// comum, de escrita so para identificar. A tecla e lida aqui, no maximo a cada 50 ms.
HRESULT STDMETHODCALLTYPE H_SetTexture(IDirect3DDevice9* dev, DWORD stage, IDirect3DBaseTexture9* tex) {
    if (tex) {
        IDirect3DTexture9* hd = nullptr;
        bool found = false;
        AcquireSRWLockShared(&g_lock);
        auto it = g_cands.find(tex);
        if (it != g_cands.end()) {
            found = true;
            if (it->second.state == 2) hd = it->second.hd;
        }
        bool pending = found && it->second.state == 0;
        ReleaseSRWLockShared(&g_lock);
        if (pending) {
            AcquireSRWLockExclusive(&g_lock);
            auto it2 = g_cands.find(tex);
            if (it2 != g_cands.end() && it2->second.state == 0) Identify(dev, tex, it2->second);
            if (it2 != g_cands.end() && it2->second.state == 2) hd = it2->second.hd;
            ReleaseSRWLockExclusive(&g_lock);
        }
        if (hd && g_s.enabled) {
            ULONGLONG now = GetTickCount64();
            if (now - g_lastPoll >= 50) {
                g_lastPoll = now;
                bool down = g_s.toggleKey && (GetAsyncKeyState(g_s.toggleKey) & 0x8000) != 0;
                if (down && !g_keyDown && GameFocused()) {
                    g_on = !g_on;
                    LOG_I("[Fontes] Tecla: fontes %s", g_on ? "nitidas" : "do jogo");
                    overlay::Notify(ui_lang::T("Fontes do HUD: %s"), ui_lang::T(g_on ? "N\xCDTIDAS" : "DO JOGO"));
                }
                g_keyDown = down;
            }
            if (g_on) return o_SetTexture(dev, stage, hd);
        }
    }
    return o_SetTexture(dev, stage, tex);
}

}  // namespace

void Configure(const Settings& s, const std::wstring& gameDir) {
    g_s = s;
    g_dir = gameDir;
    MEMORYSTATUSEX ms = {sizeof(ms)};
    g_vaMb = GlobalMemoryStatusEx(&ms) ? (ms.ullTotalVirtual >> 20) : 2048;
    if (!s.enabled && !s.diag) return;
    LoadEntries();
    LOG_I("[Fontes] %s; escala %s", s.enabled ? "Fontes nitidas ligadas" : "So diagnostico (SharpFonts=0)",
          s.scale ? (s.scale == 4 ? "4 (ini)" : "2 (ini)") : "Auto (4 em telas acima de 1440p no exe GOG, senao 2)");
}

void Reload(const Settings& s) {
    // Os desvios so existem se SharpFonts=1 ao abrir o jogo; com eles, SharpFonts liga/desliga na hora (como o F5).
    // Escala e diagnostico exigem reiniciar.
    g_s.toggleKey = s.toggleKey;
    if (!g_s.enabled) return;
    bool next = toggle_rules::AfterReload(g_on, g_iniOn, s.enabled);
    g_iniOn = s.enabled;
    if (g_on != next) {
        g_on = next;
        LOG_I("[Fontes] Ini recarregado: fontes %s", g_on ? "nitidas" : "do jogo");
    }
}

bool Live() { return g_s.enabled && !g_entries.empty(); }

void OnDeviceCreated(IDirect3DDevice9* dev) {
    if ((!g_s.enabled && !g_s.diag) || g_entries.empty()) return;
    bool ok = PatchVtable(dev, kCreateTexture, reinterpret_cast<void*>(&H_CreateTexture), reinterpret_cast<void**>(&o_CreateTexture)) &&
              PatchVtable(dev, kUpdateTexture, reinterpret_cast<void*>(&H_UpdateTexture), reinterpret_cast<void**>(&o_UpdateTexture)) &&
              PatchVtable(dev, kSetTexture, reinterpret_cast<void*>(&H_SetTexture), reinterpret_cast<void**>(&o_SetTexture));
    LOG_I("[Fontes] Desvios de textura %s", ok ? "instalados" : "FALHARAM (fontes do jogo)");
}

}  // namespace font_hd
}  // namespace sr2fix
