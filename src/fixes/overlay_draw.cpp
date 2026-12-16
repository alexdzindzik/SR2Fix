#include "fixes/overlay_draw.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <memory>

// gdiplus.h usa min/max sem std:: (o projeto define NOMINMAX).
namespace Gdiplus {
using std::max;
using std::min;
}  // namespace Gdiplus
#include <objidl.h>
#include <gdiplus.h>

#include "fixes/ui_lang.h"

namespace sr2fix {
namespace overlay_draw {
namespace {

using namespace Gdiplus;

// Paleta do exemplo do Night: roxo #8B5CF6..#A47CFF, dourado #D8B45A..#F1D58A, cinza #9AA0AA.
const Color kTextWhite(255, 255, 255, 255);
const ARGB kPurple = 0xFF8B5CF6, kPurpleLight = 0xFFA47CFF, kGray = 0xFF9AA0AA, kGoldLight = 0xFFF1D58A,
           kGold = 0xFFD8B45A, kGoldDeep = 0xFF9C7A2E;
const ARGB kGreen = 0xFF5BD46A, kRed = 0xFFFF5D5D;

Color White(float a) { return Color(static_cast<BYTE>(std::lround(a * 255)), 255, 255, 255); }
Color Rgba(int r, int g, int b, float a) {
    return Color(static_cast<BYTE>(std::lround(a * 255)), static_cast<BYTE>(r), static_cast<BYTE>(g), static_cast<BYTE>(b));
}

bool g_ok = false;
ULONG_PTR g_token = 0;

void RoundRect(GraphicsPath* p, float x, float y, float w, float h, float r) {
    r = std::min(r, std::min(w, h) / 2);
    float d = r * 2;
    p->Reset();
    if (r <= 0.01f) {
        p->AddRectangle(RectF(x, y, w, h));
        return;
    }
    p->AddArc(x, y, d, d, 180, 90);
    p->AddArc(x + w - d, y, d, d, 270, 90);
    p->AddArc(x + w - d, y + h - d, d, d, 0, 90);
    p->AddArc(x, y + h - d, d, d, 90, 90);
    p->CloseFigure();
}

struct Canvas {
    std::unique_ptr<Bitmap> bmp;
    std::unique_ptr<Graphics> g;
    int w = 0, h = 0;
    Canvas(int width, int height) : w(std::max(1, width)), h(std::max(1, height)) {
        bmp.reset(new Bitmap(w, h, PixelFormat32bppPARGB));
        g.reset(new Graphics(bmp.get()));
        g->SetSmoothingMode(SmoothingModeAntiAlias);
        g->SetPixelOffsetMode(PixelOffsetModeHalf);
        g->SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g->SetCompositingQuality(CompositingQualityHighQuality);
        g->Clear(Color(0, 0, 0, 0));
    }
    bool Valid() const { return bmp && bmp->GetLastStatus() == Gdiplus::Ok && g && g->GetLastStatus() == Gdiplus::Ok; }
    bool Export(Image* out) {
        g->Flush(FlushIntentionSync);
        BitmapData d;
        Rect r(0, 0, w, h);
        if (bmp->LockBits(&r, ImageLockModeRead, PixelFormat32bppPARGB, &d) != Gdiplus::Ok) return false;
        out->w = w;
        out->h = h;
        out->px.resize(static_cast<size_t>(w) * h);
        for (int y = 0; y < h; ++y)
            memcpy(&out->px[static_cast<size_t>(y) * w], static_cast<const uint8_t*>(d.Scan0) + y * d.Stride, w * 4u);
        bmp->UnlockBits(&d);
        return true;
    }
};

struct Fonts {
    std::unique_ptr<FontFamily> regular, semibold;
    bool Load() {
        regular.reset(new FontFamily(L"Segoe UI"));
        semibold.reset(new FontFamily(L"Segoe UI Semibold"));
        if (semibold->GetLastStatus() != Gdiplus::Ok) semibold.reset(new FontFamily(L"Segoe UI"));
        return regular->GetLastStatus() == Gdiplus::Ok;
    }
    std::unique_ptr<Font> Make(float px, bool bold) const {
        return std::unique_ptr<Font>(new Font(bold ? semibold.get() : regular.get(), px, FontStyleRegular, UnitPixel));
    }
    std::unique_ptr<Font> Heavy(float px) const {
        return std::unique_ptr<Font>(new Font(regular.get(), px, FontStyleBold, UnitPixel));
    }
};
Fonts g_fonts;

// Formato sem margens extras (medida exata), com espacos no fim contando.
std::unique_ptr<StringFormat> Format(StringAlignment h = StringAlignmentNear) {
    std::unique_ptr<StringFormat> f(StringFormat::GenericTypographic()->Clone());
    f->SetFormatFlags(f->GetFormatFlags() | StringFormatFlagsMeasureTrailingSpaces | StringFormatFlagsNoWrap);
    f->SetAlignment(h);
    f->SetLineAlignment(StringAlignmentCenter);
    return f;
}
using FontP = std::unique_ptr<Font>;

float Measure(Graphics* g, const std::wstring& t, const Font& f) {
    if (t.empty()) return 0;
    auto fmt = Format();
    RectF box;
    g->MeasureString(t.c_str(), static_cast<INT>(t.size()), &f, PointF(0, 0), fmt.get(), &box);
    return box.Width;
}

// Texto centrado na vertical em cy, a partir de x (ou terminando em x se right).
float Text(Graphics* g, const std::wstring& t, const Font& f, const Color& c, float x, float cy, bool right = false) {
    if (t.empty()) return 0;
    auto fmt = Format(right ? StringAlignmentFar : StringAlignmentNear);
    SolidBrush b(c);
    float h = f.GetHeight(g) * 1.5f;
    float w = 4000;
    RectF box(right ? x - w : x, cy - h / 2, w, h);
    g->DrawString(t.c_str(), static_cast<INT>(t.size()), &f, box, fmt.get(), &b);
    return Measure(g, t, f);
}

// Texto com espaco extra entre as letras (abas e versao).
float Spaced(Graphics* g, const std::wstring& t, const Font& f, const Color& c, float x, float cy, float spacing,
             bool draw = true) {
    float pos = x;
    for (size_t i = 0; i < t.size(); ++i) {
        std::wstring ch(1, t[i]);
        if (draw) Text(g, ch, f, c, pos, cy);
        pos += Measure(g, ch, f) + (i + 1 < t.size() ? spacing : 0);
    }
    return pos - x;
}

float Measure(Graphics* g, const std::wstring& t, const FontP& f) { return Measure(g, t, *f); }
float Text(Graphics* g, const std::wstring& t, const FontP& f, const Color& c, float x, float cy, bool right = false) {
    return Text(g, t, *f, c, x, cy, right);
}
float Spaced(Graphics* g, const std::wstring& t, const FontP& f, const Color& c, float x, float cy, float spacing,
             bool draw = true) {
    return Spaced(g, t, *f, c, x, cy, spacing, draw);
}

void FillRound(Graphics* g, float x, float y, float w, float h, float r, const Brush& b) {
    GraphicsPath p;
    RoundRect(&p, x, y, w, h, r);
    g->FillPath(&b, &p);
}

void StrokeRound(Graphics* g, float x, float y, float w, float h, float r, const Color& c, float width) {
    GraphicsPath p;
    RoundRect(&p, x + width / 2, y + width / 2, w - width, h - width, r);
    Pen pen(c, width);
    g->DrawPath(&pen, &p);
}

// Medidas do painel (base 1280x720; o exemplo do Night tinha ~660x915 px: x0,708).
const float kRadius = 16;
const float kSide = 26;          // margem lateral do conteudo
const float kTabsCy = 101, kTabsLine = 117;  // abas e divisoria
const float kBodyTop = 119, kGroupH = 36, kRowH = 40;

Color FromArgb(ARGB c, float a) { return Color(static_cast<BYTE>(std::lround(a * 255)), (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF); }

// Flor-de-lis heraldica generica (desenho proprio em vetor), dentro da caixa (x, y, w, h).
void FleurDeLis(Graphics* g, float x, float y, float w, float h) {
    auto P = [&](float u, float v) { return PointF(x + u * w, y + v * h); };
    GraphicsPath path(FillModeWinding);
    // petala do meio
    {
        PointF pts[] = {P(.50f, .00f), P(.64f, .14f), P(.66f, .36f), P(.50f, .60f),
                        P(.34f, .36f), P(.36f, .14f), P(.50f, .00f)};
        path.StartFigure();
        path.AddBeziers(pts, 7);
        path.CloseFigure();
    }
    // petalas dos lados (a direita e o espelho da esquerda)
    for (int side = 0; side < 2; ++side) {
        auto Q = [&](float u, float v) { return side == 0 ? P(u, v) : P(1.0f - u, v); };
        PointF pts[] = {Q(.45f, .60f), Q(.36f, .42f), Q(.20f, .26f), Q(.07f, .33f),
                        Q(-.02f, .40f), Q(.02f, .56f), Q(.14f, .58f),
                        Q(.22f, .59f), Q(.26f, .50f), Q(.20f, .46f),
                        Q(.30f, .45f), Q(.38f, .56f), Q(.40f, .66f)};
        path.StartFigure();
        path.AddBeziers(pts, 13);
        path.CloseFigure();
    }
    // faixa
    {
        GraphicsPath band;
        RoundRect(&band, x + .27f * w, y + .60f * h, .46f * w, .08f * h, .03f * h);
        path.AddPath(&band, FALSE);
    }
    // pe: tres pontas
    {
        PointF pts[] = {P(.44f, .68f), P(.42f, .78f), P(.36f, .88f), P(.27f, .95f),
                        P(.38f, .98f), P(.46f, .92f), P(.50f, .84f),
                        P(.54f, .92f), P(.62f, .98f), P(.73f, .95f),
                        P(.64f, .88f), P(.58f, .78f), P(.56f, .68f)};
        path.StartFigure();
        path.AddBeziers(pts, 13);
        path.CloseFigure();
        PointF tip[] = {P(.47f, .68f), P(.50f, 1.0f), P(.53f, .68f)};
        path.StartFigure();
        path.AddPolygon(tip, 3);
    }
    // sombra leve, ouro em degrade (claro em cima, escuro embaixo) e um contorno fino para o relevo
    {
        Matrix m;
        m.Translate(0, h * 0.04f);
        GraphicsPath shadow;
        shadow.AddPath(&path, FALSE);
        shadow.Transform(&m);
        SolidBrush sb(Rgba(0, 0, 0, 0.45f));
        g->FillPath(&sb, &shadow);
    }
    LinearGradientBrush gold(PointF(x, y), PointF(x, y + h), Color(kGoldLight), Color(kGoldDeep));
    Color cols[] = {Color(kGoldLight), Color(kGold), Color(kGoldDeep)};
    REAL pos[] = {0.0f, 0.45f, 1.0f};
    gold.SetInterpolationColors(cols, pos, 3);
    g->FillPath(&gold, &path);
}

// Icones em contorno do rodape.
float RoundKey(Graphics* g, float x, float cy, const wchar_t* text, float s, float fontPx) {
    FontP f = g_fonts.Make(fontPx * 0.72f, true);
    float w = Measure(g, text, f) + 7 * s, h = 11.5f * s;
    StrokeRound(g, x, cy - h / 2, w, h, h / 2, FromArgb(kGray, 0.9f), std::max(1.0f, 0.9f * s));
    auto fmt = Format(StringAlignmentCenter);
    SolidBrush tb(FromArgb(kGray, 1));
    g->DrawString(text, -1, f.get(), RectF(x, cy - h / 2, w, h), fmt.get(), &tb);
    return w;
}

float CircleButton(Graphics* g, float x, float cy, ARGB color, const wchar_t* letter, float s, float fontPx) {
    float d = 12 * s;
    Pen pen(Color(color), std::max(1.0f, 1.1f * s));
    g->DrawEllipse(&pen, x + 0.5f * s, cy - d / 2 + 0.5f * s, d - s, d - s);
    FontP f = g_fonts.Make(fontPx * 0.75f, true);
    auto fmt = Format(StringAlignmentCenter);
    SolidBrush tb{Color(color)};
    g->DrawString(letter, -1, f.get(), RectF(x, cy - d / 2, d, d), fmt.get(), &tb);
    return d;
}

float DpadIcon(Graphics* g, float x, float cy, float s) {
    float d = 12 * s, t = 4 * s, a = d / 2;
    PointF c(x + a, cy);
    PointF pts[] = {PointF(c.X - t / 2, c.Y - a), PointF(c.X + t / 2, c.Y - a), PointF(c.X + t / 2, c.Y - t / 2),
                    PointF(c.X + a, c.Y - t / 2), PointF(c.X + a, c.Y + t / 2), PointF(c.X + t / 2, c.Y + t / 2),
                    PointF(c.X + t / 2, c.Y + a), PointF(c.X - t / 2, c.Y + a), PointF(c.X - t / 2, c.Y + t / 2),
                    PointF(c.X - a, c.Y + t / 2), PointF(c.X - a, c.Y - t / 2), PointF(c.X - t / 2, c.Y - t / 2)};
    Pen pen(FromArgb(kGray, 0.95f), std::max(1.0f, 0.9f * s));
    pen.SetLineJoin(LineJoinRound);
    g->DrawPolygon(&pen, pts, 12);
    return d;
}

void ClockIcon(Graphics* g, float x, float cy, float s) {
    float d = 11 * s;
    Pen pen(FromArgb(kGray, 1), std::max(1.0f, 1.0f * s));
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    g->DrawEllipse(&pen, x, cy - d / 2, d, d);
    PointF c(x + d / 2, cy);
    g->DrawLine(&pen, c, PointF(c.X, c.Y - d * 0.30f));
    g->DrawLine(&pen, c, PointF(c.X + d * 0.22f, c.Y + d * 0.10f));
}

// Vidro do painel/aviso: forma arredondada, fundo carvao, brilho roxo no topo, borda lilas -> dourado.
void Glass(Graphics* g, float x, float y, float w, float h, float r, float s, bool glow) {
    GraphicsPath shape;
    RoundRect(&shape, x, y, w, h, r);
    LinearGradientBrush body(PointF(x, y), PointF(x, y + h), Rgba(24, 24, 31, 0.90f), Rgba(14, 14, 19, 0.92f));
    g->SetCompositingMode(CompositingModeSourceCopy);
    g->FillPath(&body, &shape);
    g->SetCompositingMode(CompositingModeSourceOver);
    if (glow) {
        Region clip(&shape);
        g->SetClip(&clip);
        GraphicsPath ell;
        ell.AddEllipse(x + w * 0.40f - w * 0.70f, y - 110 * s, w * 1.4f, 230 * s);
        PathGradientBrush pg(&ell);
        pg.SetCenterPoint(PointF(x + w * 0.40f, y - 10 * s));
        pg.SetCenterColor(Rgba(139, 92, 246, 0.20f));
        Color surround = Rgba(139, 92, 246, 0.0f);
        INT n = 1;
        pg.SetSurroundColors(&surround, &n);
        g->FillPath(&pg, &ell);
        g->ResetClip();
    }
    // borda: lilas no canto de cima a esquerda, dourado claro em cima a direita e na lateral, apagada embaixo
    LinearGradientBrush edge(PointF(x, y), PointF(x + w, y + h), Color(kPurple), Color(kGold));
    Color cols[] = {Rgba(176, 140, 255, 0.85f), Rgba(241, 213, 138, 0.80f), Rgba(216, 180, 90, 0.40f), Rgba(216, 180, 90, 0.12f)};
    REAL pos[] = {0.0f, 0.38f, 0.70f, 1.0f};
    edge.SetInterpolationColors(cols, pos, 4);
    float bw = std::max(1.0f, std::round(1.2f * s));
    Pen pen(&edge, bw);
    GraphicsPath border;
    RoundRect(&border, x + bw / 2, y + bw / 2, w - bw, h - bw, r);
    g->DrawPath(&pen, &border);
}

float BodyHeight(const Panel& p) {
    float h = 0;
    for (const Row& r : p.rows) h += (r.group.empty() ? 0 : kGroupH) + kRowH;
    return h;
}

}  // namespace

bool Init() {
    if (g_ok) return true;
    GdiplusStartupInput in;
    if (GdiplusStartup(&g_token, &in, nullptr) != Gdiplus::Ok) return false;
    g_ok = g_fonts.Load();
    return g_ok;
}

float BodySpace() { return kPanelH - kBodyTop - kFooterH - 8; }

bool Background(const Panel& p, float s, Image* out) {
    if (!g_ok) return false;
    const float m = std::ceil(kShadow * s);
    const float W = std::round(kPanelW * s), H = std::round(kPanelH * s), R = kRadius * s;
    Canvas c(static_cast<int>(W + 2 * m), static_cast<int>(H + 2 * m));
    if (!c.Valid()) return false;
    Graphics* g = c.g.get();

    // sombra: contornos cada vez maiores e mais fracos, um pouco para baixo
    const int steps = 14;
    for (int i = steps; i >= 1; --i) {
        float grow = (kShadow - 6) * s * i / steps;
        float a = 0.09f * (1.0f - static_cast<float>(i) / (steps + 1));
        SolidBrush sb(Rgba(0, 0, 0, a));
        FillRound(g, m - grow, m - grow + 6 * s, W + 2 * grow, H + 2 * grow, R + grow, sb);
    }
    Glass(g, m, m, W, H, R, s, true);
    const float line = std::max(1.0f, std::round(s));
    {
        GraphicsPath shape;
        RoundRect(&shape, m, m, W, H, R);
        Region clip(&shape);
        g->SetClip(&clip);
        // divisoria das abas
        SolidBrush div(White(0.10f));
        g->FillRectangle(&div, m, m + kTabsLine * s, W, line);
        // rodape: mais escuro, com divisoria
        float fy = m + H - std::round(kFooterH * s);
        SolidBrush fb(Rgba(0, 0, 0, 0.22f));
        g->FillRectangle(&fb, m, fy, W, H - (fy - m));
        g->FillRectangle(&div, m, fy, W, line);
        g->ResetClip();

        // dicas: separador vertical e icones em contorno, encolhendo o texto se nao couber
        float cy = fy + std::round(kFooterH * s) / 2;
        float x0 = m + (kStatsX + kStatsW + 8) * s, right = m + W - 18 * s;
        SolidBrush sep(White(0.14f));
        g->FillRectangle(&sep, x0, cy - 8 * s, line, 16 * s);
        x0 += 10 * s;
        float fontPx = 10.5f * s;
        for (int tries = 0; tries < 6; ++tries) {
            FontP f = g_fonts.Make(fontPx, false);
            float gap = 4 * s, group = 10 * s;
            float need = RoundKey(g, 0, -100, L"LB", s, fontPx) + 3 * s + RoundKey(g, 0, -100, L"RB", s, fontPx) + gap +
                         Measure(g, Widen(ui_lang::T("Navegar Abas")), f) + group + 12 * s + gap + Measure(g, Widen(ui_lang::T("Selecionar")), f) + group +
                         12 * s + gap + Measure(g, Widen(ui_lang::T("Confirmar")), f) + group + 12 * s + gap + Measure(g, Widen(ui_lang::T("Fechar")), f);
            if (x0 + need <= right || tries == 5) break;
            fontPx *= 0.94f;
        }
        {
            FontP f = g_fonts.Make(fontPx, false);
            Color hint = Rgba(200, 204, 212, 1.0f);
            float gap = 4 * s, group = 10 * s, x = x0;
            x += RoundKey(g, x, cy, L"LB", s, fontPx) + 3 * s;
            x += RoundKey(g, x, cy, L"RB", s, fontPx) + gap;
            x += Text(g, Widen(ui_lang::T("Navegar Abas")), f, hint, x, cy) + group;
            x += DpadIcon(g, x, cy, s) + gap;
            x += Text(g, Widen(ui_lang::T("Selecionar")), f, hint, x, cy) + group;
            x += CircleButton(g, x, cy, kGreen, L"A", s, fontPx) + gap;
            x += Text(g, Widen(ui_lang::T("Confirmar")), f, hint, x, cy) + group;
            x += CircleButton(g, x, cy, kRed, L"B", s, fontPx) + gap;
            Text(g, Widen(ui_lang::T("Fechar")), f, hint, x, cy);
        }
    }
    // cabecalho: flor-de-lis dourada, "SR2 FIX" e versao/exe
    {
        FleurDeLis(g, m + 22 * s, m + 22 * s, 38 * s, 45 * s);
        FontP title = g_fonts.Heavy(22.5f * s);
        Text(g, L"SR2 FIX", title, kTextWhite, m + 72 * s, m + 41 * s);
        FontP sub = g_fonts.Make(10.5f * s, false);
        std::wstring ver = L"v" + p.version + L" \x2022 " + (p.exe.empty() ? std::wstring(L"OVERLAY") : p.exe);
        Spaced(g, ver, sub, FromArgb(kGray, 1), m + 72.5f * s, m + 62 * s, 0.3f * s);
    }
    return c.Export(out);
}

bool Content(const Panel& p, float s, Image* out) {
    if (!g_ok) return false;
    const float W = std::round(kPanelW * s), H = std::round(kPanelH * s);
    Canvas c(static_cast<int>(W), static_cast<int>(H));
    if (!c.Valid()) return false;
    Graphics* g = c.g.get();
    const float line = std::max(1.0f, std::round(s));
    const float left = kSide * s, right = W - kSide * s;

    // abas: maiusculas semibold, a ativa em branco com sublinhado roxo arredondado
    {
        FontP f = g_fonts.Make(12 * s, true);
        float avail = right - left, sum = 0;
        std::vector<float> widths;
        for (const std::wstring& t : p.tabs) {
            widths.push_back(Measure(g, t, f));
            sum += widths.back();
        }
        float gap = p.tabs.size() > 1 ? std::min(24 * s, (avail - sum) / (p.tabs.size() - 1)) : 0;
        float x = left;
        for (size_t i = 0; i < p.tabs.size(); ++i) {
            bool active = static_cast<int>(i) == p.activeTab;
            Text(g, p.tabs[i], f, active ? White(1) : Rgba(200, 204, 212, 0.80f), x, kTabsCy * s);
            if (active) {
                LinearGradientBrush ub(PointF(x, 0), PointF(x + widths[i], 0), Color(kPurple), Color(kPurpleLight));
                FillRound(g, x, (kTabsLine - 3.5f) * s, widths[i], 3 * s, 1.5f * s, ub);
            }
            x += widths[i] + gap;
        }
    }
    // corpo: grupos e linhas; rola se a pagina nao couber (a linha escolhida fica sempre visivel)
    const float top = kBodyTop * s, bottom = H - (kFooterH + 4) * s;
    float total = BodyHeight(p) * s, scroll = 0;
    if (total > bottom - top) {
        float y = 0;
        for (const Row& r : p.rows) {
            y += r.group.empty() ? 0 : kGroupH * s;
            if (r.selected) {
                scroll = std::max(0.0f, std::min(y + kRowH * s - (bottom - top) + 6 * s, total - (bottom - top)));
                break;
            }
            y += kRowH * s;
        }
    }
    Region body(RectF(0, top, W, bottom - top));
    g->SetClip(&body);
    FontP label = g_fonts.Make(13.5f * s, false), labelSel = g_fonts.Make(13.5f * s, true);
    FontP groupF = g_fonts.Make(11 * s, true), mark = g_fonts.Make(9.5f * s, false);
    FontP value = g_fonts.Make(11.5f * s, false), valueBold = g_fonts.Make(12 * s, true);
    float y = top - scroll;
    for (size_t i = 0; i < p.rows.size(); ++i) {
        const Row& r = p.rows[i];
        if (!r.group.empty()) {
            float cy = y + kGroupH * s * 0.62f;
            float tw = Spaced(g, r.group, groupF, Rgba(154, 160, 170, 0.95f), left, cy, 0.4f * s);
            SolidBrush gl(White(0.12f));
            g->FillRectangle(&gl, left + tw + 10 * s, std::round(cy), right - (left + tw + 10 * s), line);
            y += kGroupH * s;
        }
        float cy = y + kRowH * s / 2;
        bool lastInGroup = i + 1 == p.rows.size() || !p.rows[i + 1].group.empty();
        if (r.selected) {
            LinearGradientBrush sel(PointF(left - 12 * s, 0), PointF(right + 12 * s, 0), Rgba(139, 92, 246, 0.20f),
                                    Rgba(139, 92, 246, 0.07f));
            FillRound(g, left - 12 * s, y + 2 * s, right - left + 24 * s, kRowH * s - 4 * s, 8 * s, sel);
            SolidBrush accent{Color(kPurpleLight)};
            FillRound(g, left - 12 * s, y + 10 * s, 2.5f * s, kRowH * s - 20 * s, 1.25f * s, accent);
        } else if (!lastInGroup) {
            SolidBrush sep(White(0.08f));
            g->FillRectangle(&sep, left, y + kRowH * s - line, right - left, line);
        }
        float x = left;
        x += Text(g, r.label, r.selected ? labelSel : label, r.selected ? White(1) : Rgba(236, 238, 242, 0.92f), x, cy);
        if (r.reopen) Text(g, Widen(ui_lang::T("(ao reabrir)")), mark, Rgba(154, 160, 170, 0.75f), x + 6 * s, cy + 0.5f * s);
        switch (r.type) {
        case RowType::Toggle: {
            float tw = 35 * s, th = 20 * s, tx = right - tw, ty = cy - th / 2, knob = 14.5f * s;
            if (r.on) {
                for (int k = 3; k >= 1; --k) {  // brilho roxo
                    SolidBrush gb(Rgba(139, 92, 246, 0.07f));
                    FillRound(g, tx - k * 1.5f * s, ty - k * 1.5f * s, tw + k * 3 * s, th + k * 3 * s, th / 2 + k * 1.5f * s, gb);
                }
                LinearGradientBrush track(PointF(tx, 0), PointF(tx + tw, 0), Color(kPurple), Color(kPurpleLight));
                FillRound(g, tx, ty, tw, th, th / 2, track);
            } else {
                SolidBrush track(Rgba(62, 64, 74, 1.0f));
                FillRound(g, tx, ty, tw, th, th / 2, track);
            }
            float kx = r.on ? tx + tw - 2.5f * s - knob : tx + 2.5f * s;
            SolidBrush kb(r.on ? White(1) : Rgba(150, 154, 164, 1.0f));
            g->FillEllipse(&kb, kx, cy - knob / 2, knob, knob);
            break;
        }
        case RowType::Slider: {
            const float valueW = 40 * s, bw = 124 * s, bh = 3 * s;
            Text(g, r.value, value, Rgba(200, 204, 212, 1.0f), right, cy, true);
            float bx = right - valueW - bw;
            SolidBrush track(White(0.18f));
            FillRound(g, bx, cy - bh / 2, bw, bh, bh / 2, track);
            float f = std::max(0.0f, std::min(1.0f, r.frac)), kx = bx + bw * f;
            if (f > 0) {
                LinearGradientBrush fill(PointF(bx, 0), PointF(bx + bw, 0), Color(kPurple), Color(kPurpleLight));
                FillRound(g, bx, cy - bh / 2, std::max(bh, bw * f), bh, bh / 2, fill);
            }
            float kd = 11 * s;
            SolidBrush ring{Color(kPurple)};
            g->FillEllipse(&ring, kx - kd / 2 - 1.5f * s, cy - kd / 2 - 1.5f * s, kd + 3 * s, kd + 3 * s);
            SolidBrush knob(White(1));
            g->FillEllipse(&knob, kx - kd / 2, cy - kd / 2, kd, kd);
            break;
        }
        case RowType::Stepper: {
            float bw = 170 * s, bh = 26 * s, bx = right - bw, by = cy - bh / 2;
            SolidBrush bg(Rgba(0, 0, 0, 0.25f));
            FillRound(g, bx, by, bw, bh, 6 * s, bg);
            StrokeRound(g, bx, by, bw, bh, 6 * s, White(r.selected ? 0.28f : 0.16f), line);
            Pen chev(FromArgb(kGray, 1), std::max(1.0f, 1.2f * s));
            chev.SetStartCap(LineCapRound);
            chev.SetEndCap(LineCapRound);
            chev.SetLineJoin(LineJoinRound);
            float a = 3.5f * s, lx = bx + 12 * s, rx = bx + bw - 12 * s;
            PointF lp[] = {PointF(lx + a * 0.6f, cy - a), PointF(lx - a * 0.4f, cy), PointF(lx + a * 0.6f, cy + a)};
            PointF rp[] = {PointF(rx - a * 0.6f, cy - a), PointF(rx + a * 0.4f, cy), PointF(rx - a * 0.6f, cy + a)};
            g->DrawLines(&chev, lp, 3);
            g->DrawLines(&chev, rp, 3);
            auto fmt = Format(StringAlignmentCenter);
            SolidBrush tb(kTextWhite);
            g->DrawString(r.value.c_str(), static_cast<INT>(r.value.size()), valueBold.get(), RectF(bx + 20 * s, by, bw - 40 * s, bh),
                          fmt.get(), &tb);
            break;
        }
        case RowType::Text:
            Text(g, r.value, valueBold, kTextWhite, right, cy, true);
            break;
        }
        y += kRowH * s;
    }
    g->ResetClip();
    return c.Export(out);
}

bool Stats(const std::wstring& fps, const std::wstring& clock, float s, Image* out) {
    if (!g_ok) return false;
    Canvas c(static_cast<int>(std::round(kStatsW * s)), static_cast<int>(std::round(kFooterH * s)));
    if (!c.Valid()) return false;
    Graphics* g = c.g.get();
    FontP num = g_fonts.Make(10.5f * s, true);
    float cy = c.h / 2.0f, x = 0;
    ClockIcon(g, x, cy, s);
    x += 15 * s;
    x += Text(g, clock, num, Rgba(220, 224, 230, 1.0f), x, cy) + 10 * s;
    Text(g, fps + L" FPS", num, Rgba(220, 224, 230, 1.0f), x, cy);
    return c.Export(out);
}

bool Notice(const std::wstring& label, const std::wstring& state, float s, Image* out) {
    if (!g_ok) return false;
    FontP f = g_fonts.Make(13 * s, false), fb = g_fonts.Make(13 * s, true);
    float tw = 0, pad = 16 * s, dot = 7 * s, glow = 6 * s, h = 36 * s;
    {
        Canvas probe(4, 4);
        tw = Measure(probe.g.get(), label, f) + Measure(probe.g.get(), state, fb);
    }
    Canvas c(static_cast<int>(std::ceil(pad + glow * 2 + dot + 10 * s + tw + pad)), static_cast<int>(std::ceil(h)));
    if (!c.Valid()) return false;
    Graphics* g = c.g.get();
    float W = static_cast<float>(c.w), H = static_cast<float>(c.h);
    Glass(g, 0, 0, W, H, 10 * s, s, false);
    float cx = pad + glow + dot / 2, cy = H / 2;
    for (int i = 4; i >= 1; --i) {  // brilho do ponto
        float r = dot / 2 + glow * i / 4;
        SolidBrush gb(Rgba(139, 92, 246, 0.12f));
        g->FillEllipse(&gb, cx - r, cy - r, r * 2, r * 2);
    }
    SolidBrush db{Color(kPurpleLight)};
    g->FillEllipse(&db, cx - dot / 2, cy - dot / 2, dot, dot);
    float x = cx + dot / 2 + 10 * s;
    x += Text(g, label, f, Rgba(220, 224, 230, 1.0f), x, cy);
    Text(g, state, fb, kTextWhite, x, cy);
    return c.Export(out);
}

}  // namespace overlay_draw
}  // namespace sr2fix
