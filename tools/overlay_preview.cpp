// Previa do visual do overlay fora do jogo: desenha o painel (com os itens e valores reais do sr2fix.ini dado) e um
// aviso por cima de uma foto do jogo, com o mesmo codigo do overlay (overlay_draw), e grava em PNG.
//   overlay_preview <foto.png> <saida.png> [sr2fix.ini] [pagina] [linha]
// A escala sai da altura da foto (1440 linhas = x2), como no jogo. Usa so o GDI+ do Windows.
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace Gdiplus {
using std::max;
using std::min;
}  // namespace Gdiplus
#include <objidl.h>
#include <gdiplus.h>

#include "core/config.h"
#include "fixes/overlay_draw.h"
#include "fixes/overlay_items.h"

using namespace sr2fix;

static bool ReadText(const wchar_t* path, std::string* out) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path, L"rb") != 0 || !f) return false;
    char b[4096];
    size_t n;
    while ((n = fread(b, 1, sizeof(b), f)) > 0) out->append(b, n);
    fclose(f);
    return true;
}

static void Blend(Gdiplus::Bitmap* dst, const overlay_draw::Image& img, int x0, int y0) {
    Gdiplus::BitmapData d;
    Gdiplus::Rect r(0, 0, static_cast<INT>(dst->GetWidth()), static_cast<INT>(dst->GetHeight()));
    if (dst->LockBits(&r, Gdiplus::ImageLockModeRead | Gdiplus::ImageLockModeWrite, PixelFormat32bppARGB, &d) != Gdiplus::Ok)
        return;
    for (int y = 0; y < img.h; ++y) {
        int ty = y0 + y;
        if (ty < 0 || ty >= r.Height) continue;
        uint32_t* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(d.Scan0) + ty * d.Stride);
        for (int x = 0; x < img.w; ++x) {
            int tx = x0 + x;
            if (tx < 0 || tx >= r.Width) continue;
            uint32_t s = img.px[static_cast<size_t>(y) * img.w + x], t = row[tx];
            uint32_t a = s >> 24, inv = 255 - a, out = 0xFF000000;
            for (int sh = 0; sh <= 16; sh += 8) {
                uint32_t c = ((s >> sh) & 0xFF) + (((t >> sh) & 0xFF) * inv + 127) / 255;  // mesma conta da placa
                out |= std::min<uint32_t>(c, 255) << sh;
            }
            row[tx] = out;
        }
    }
    dst->UnlockBits(&d);
}

static int EncoderPng(CLSID* clsid) {
    UINT n = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&n, &size);
    if (!size) return -1;
    std::string buf(size, '\0');
    auto* info = reinterpret_cast<Gdiplus::ImageCodecInfo*>(&buf[0]);
    Gdiplus::GetImageEncoders(n, size, info);
    for (UINT i = 0; i < n; ++i)
        if (wcscmp(info[i].MimeType, L"image/png") == 0) {
            *clsid = info[i].Clsid;
            return 0;
        }
    return -1;
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "uso: overlay_preview <foto.png> <saida.png> [sr2fix.ini] [pagina] [linha]\n");
        return 2;
    }
    if (!overlay_draw::Init()) {
        std::fprintf(stderr, "GDI+ nao iniciou\n");
        return 1;
    }
    std::unique_ptr<Gdiplus::Bitmap> photo(Gdiplus::Bitmap::FromFile(argv[1]));
    if (!photo || photo->GetLastStatus() != Gdiplus::Ok) {
        std::fprintf(stderr, "nao abri a foto\n");
        return 1;
    }
    const int W = static_cast<int>(photo->GetWidth()), H = static_cast<int>(photo->GetHeight());
    Gdiplus::Bitmap canvas(W, H, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(&canvas);
        g.DrawImage(photo.get(), 0, 0, W, H);
    }

    overlay_menu::Values values;
    std::string text;
    if (argc > 3 && ReadText(argv[3], &text)) {
        IniData ini = ParseIni(text);
        for (const auto& sec : ini)
            for (const auto& kv : sec.second) values[sec.first + "." + kv.first] = kv.second;
    }
    ui_lang::Set(ConfigFromIni(ParseIni(text)).overlayLanguage);
    overlay_menu::State st;
    st.page = argc > 4 ? _wtoi(argv[4]) : 1;
    st.row = argc > 5 ? _wtoi(argv[5]) : 0;
    overlay_draw::Panel p = overlay_items::MakeView(overlay_items::Items(), values, st, [](const overlay_menu::Item& it) {
        return it.live != overlay_menu::Live::Restart;  // na previa: so os de reabrir ficam marcados
    });
    p.version = overlay_draw::Widen(SR2FIX_VERSION);
    p.exe = L"GOG";

    const float s = std::round(H / 720.0f * 100.0f) / 100.0f;
    overlay_draw::Image bg, content, stats, notice;
    if (!overlay_draw::Background(p, s, &bg) || !overlay_draw::Content(p, s, &content) ||
        !overlay_draw::Stats(L"118", L"23:14", s, &stats) ||
        !overlay_draw::Notice(overlay_draw::Widen(ui_lang::T("Fontes n\xEDtidas do HUD")) + L": ", overlay_draw::Widen(ui_lang::T("LIGADO")), s, &notice)) {
        std::fprintf(stderr, "desenho falhou\n");
        return 1;
    }
    const int px = static_cast<int>(std::floor(overlay_draw::kPanelX * s)), py = static_cast<int>(std::floor(overlay_draw::kPanelY * s));
    const int m = static_cast<int>(std::ceil(overlay_draw::kShadow * s));
    Blend(&canvas, bg, px - m, py - m);
    Blend(&canvas, content, px, py);
    Blend(&canvas, stats, px + static_cast<int>(std::floor(overlay_draw::kStatsX * s)),
          py + static_cast<int>(std::floor(overlay_draw::StatsY() * s)));
    const int areaL = static_cast<int>((overlay_draw::kPanelX + overlay_draw::kPanelW) * s);  // painel aberto: ao lado dele
    Blend(&canvas, notice, (areaL + W - notice.w) / 2, static_cast<int>(std::floor(overlay_draw::kNoticeY * s)));

    CLSID png;
    if (EncoderPng(&png) != 0 || canvas.Save(argv[2], &png, nullptr) != Gdiplus::Ok) {
        std::fprintf(stderr, "nao gravei o PNG\n");
        return 1;
    }
    std::printf("previa %dx%d, escala %.2f: painel %dx%d\n", W, H, s, bg.w, bg.h);
    return 0;
}
