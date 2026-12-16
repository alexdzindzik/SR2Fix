#include "fixes/screenshot.h"

#include <d3d9.h>

#include <cstdint>
#include <cstdio>
#include <vector>

#include "core/log.h"

namespace sr2fix {
namespace screenshot {
namespace {

std::wstring g_req;
unsigned g_frame = 0;

bool ReadRequest(std::wstring* out) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_req.c_str(), L"rb") || !f) return false;
    char buf[1024] = {};
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    DeleteFileW(g_req.c_str());
    while (n && (buf[n - 1] == '\r' || buf[n - 1] == '\n' || buf[n - 1] == ' ')) buf[--n] = 0;
    if (!n) return false;
    wchar_t w[1024];
    int len = MultiByteToWideChar(CP_UTF8, 0, buf, -1, w, 1024);
    if (len <= 1) return false;
    *out = w;
    return true;
}

// BMP de 24 bits a partir de pixels X8R8G8B8/A8R8G8B8: metade do tamanho (media de 2x2) ou tamanho cheio.
bool WriteBmp(const std::wstring& path, const uint8_t* px, int pitch, int w, int h, bool full) {
    int ow = full ? w : w / 2, oh = full ? h : h / 2, row = (ow * 3 + 3) & ~3;
    std::vector<uint8_t> img(static_cast<size_t>(row) * oh);
    for (int y = 0; full && y < oh; ++y) {
        const uint8_t* a = px + static_cast<size_t>(y) * pitch;
        uint8_t* o = img.data() + static_cast<size_t>(oh - 1 - y) * row;
        for (int x = 0; x < ow; ++x)
            for (int c = 0; c < 3; ++c) o[x * 3 + c] = a[4 * x + c];
    }
    for (int y = 0; !full && y < oh; ++y) {
        const uint8_t* a = px + static_cast<size_t>(2 * y) * pitch;
        const uint8_t* b = a + pitch;
        uint8_t* o = img.data() + static_cast<size_t>(oh - 1 - y) * row;  // BMP de baixo para cima
        for (int x = 0; x < ow; ++x)
            for (int c = 0; c < 3; ++c)
                o[x * 3 + c] = static_cast<uint8_t>((a[8 * x + c] + a[8 * x + 4 + c] + b[8 * x + c] + b[8 * x + 4 + c] + 2) / 4);
    }
#pragma pack(push, 1)
    struct {
        uint16_t type;
        uint32_t size;
        uint32_t reserved;
        uint32_t offset;
        uint32_t hsize;
        int32_t w, h;
        uint16_t planes, bpp;
        uint32_t comp, imgSize;
        int32_t xppm, yppm;
        uint32_t used, important;
    } hdr = {0x4D42, 0, 0, 54, 40, ow, oh, 1, 24, 0, 0, 2835, 2835, 0, 0};
#pragma pack(pop)
    hdr.imgSize = static_cast<uint32_t>(img.size());
    hdr.size = 54 + hdr.imgSize;
    std::wstring tmp = path + L".tmp";
    FILE* f = nullptr;
    if (_wfopen_s(&f, tmp.c_str(), L"wb") || !f) return false;
    bool ok = fwrite(&hdr, 54, 1, f) == 1 && fwrite(img.data(), 1, img.size(), f) == img.size();
    fclose(f);
    if (!ok) return false;
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;  // aparece inteiro, de uma vez
}

void Capture(IDirect3DDevice9* dev, const std::wstring& out) {
    IDirect3DSurface9 *bb = nullptr, *rt = nullptr, *sys = nullptr;
    D3DSURFACE_DESC d = {};
    HRESULT hr = dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb);
    if (SUCCEEDED(hr)) hr = bb->GetDesc(&d);
    if (SUCCEEDED(hr) && d.Format != D3DFMT_X8R8G8B8 && d.Format != D3DFMT_A8R8G8B8) hr = E_NOTIMPL;
    // Copia para um alvo sem multisample (o backbuffer pode ter) e dai para a memoria do sistema.
    if (SUCCEEDED(hr)) hr = dev->CreateRenderTarget(d.Width, d.Height, d.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &rt, nullptr);
    if (SUCCEEDED(hr)) hr = dev->StretchRect(bb, nullptr, rt, nullptr, D3DTEXF_NONE);
    if (SUCCEEDED(hr)) hr = dev->CreateOffscreenPlainSurface(d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM, &sys, nullptr);
    if (SUCCEEDED(hr)) hr = dev->GetRenderTargetData(rt, sys);
    D3DLOCKED_RECT lr = {};
    bool written = false;
    if (SUCCEEDED(hr)) hr = sys->LockRect(&lr, nullptr, D3DLOCK_READONLY);
    if (SUCCEEDED(hr)) {
        written = WriteBmp(out, static_cast<const uint8_t*>(lr.pBits), lr.Pitch, static_cast<int>(d.Width),
                           static_cast<int>(d.Height), out.find(L"_full.") != std::wstring::npos);
        sys->UnlockRect();
    }
    if (sys) sys->Release();
    if (rt) rt->Release();
    if (bb) bb->Release();
    if (written) LOG_I("[Foto] Tela gravada de dentro do jogo (%ux%u)", d.Width, d.Height);
    else LOG_W("[Foto] Nao foi possivel gravar a tela (0x%08lX, formato %d)", static_cast<unsigned long>(hr), d.Format);
}

}  // namespace

void Configure(const std::wstring& gameDir) { g_req = gameDir + L"\\sr2fix_shot.req"; }

void OnPresent(IDirect3DDevice9* dev) {
    if (g_req.empty() || (++g_frame % 10) != 0) return;
    if (GetFileAttributesW(g_req.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    std::wstring out;
    if (ReadRequest(&out)) Capture(dev, out);
}

}  // namespace screenshot
}  // namespace sr2fix
