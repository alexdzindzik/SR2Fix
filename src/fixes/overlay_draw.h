#pragma once
// Visual do overlay, refeito pelo exemplo que o Night mandou em 16/12/2026 (vidro escuro alto a esquerda, borda
// lilas -> dourado, flor-de-lis dourada, abas, grupos, chaves, sliders e seletores, rodape com icones).
// Desenha com o GDI+ do proprio Windows (antialias, degradês, cantos arredondados) em imagens ARGB pre-multiplicadas
// que o overlay manda para a placa como texturas. Medidas em base 1280x720; s = altura da tela / 720 (x2 em 1440p,
// x3 em 4K) vezes o Scale do ini. Usado tambem pelo tools/overlay_preview (previa em PNG fora do jogo).
#include <cstdint>
#include <string>
#include <vector>

namespace sr2fix {
namespace overlay_draw {

// Medidas do mockup (base 1280x720).
// Painel alto a esquerda. O exemplo ocupava ~90% da tela com 10 itens; a nossa pagina mais longa tem 7 itens e 2
// grupos, entao a altura cabe nela sem sobrar vazio (73% da tela).
const float kPanelX = 48, kPanelY = 36, kPanelW = 470, kPanelH = 524;
const float kShadow = 28;           // margem da sombra em volta do painel (a imagem do fundo e maior)
const float kFooterH = 36;          // rodape
const float kStatsX = 18, kStatsW = 104;  // relogio + hora + FPS (camada atualizada 2x por segundo)
// Avisos: centrados no alto (no canto direito ficam o dinheiro e a vida do HUD); com o painel aberto, centrados no
// espaco que sobra ao lado dele.
const float kNoticeY = 40, kNoticeGap = 10;

struct Image {
    int w = 0, h = 0;
    std::vector<uint32_t> px;  // ARGB pre-multiplicado, linha a linha de cima para baixo
};

enum class RowType { Toggle, Slider, Stepper, Text };

struct Row {
    std::wstring group;     // nao vazio: comeca um grupo com este titulo (maiusculas) antes da linha
    std::wstring label;
    bool reopen = false;    // marca "ao reabrir"
    RowType type = RowType::Text;
    bool on = false;        // Toggle
    float frac = 0.0f;      // Slider: 0..1
    std::wstring value;     // Slider, Stepper e Text
    bool selected = false;
};

struct Panel {
    std::wstring version, exe;
    std::vector<std::wstring> tabs;
    int activeTab = 0;
    std::vector<Row> rows;
};

// Liga o GDI+ (uma vez, fora do DllMain). false = sem desenho.
bool Init();
// Fundo fixo do painel: sombra, vidro, brilho roxo, borda, cabecalho com a flor-de-lis, rodape com as dicas.
// A imagem tem kShadow*s de margem em cada lado (o painel comeca em (margem, margem)).
bool Background(const Panel& p, float s, Image* out);
// Abas, grupos e linhas, fundo transparente, do tamanho do painel. Rola se a pagina nao couber.
bool Content(const Panel& p, float s, Image* out);
// Relogio + hora do jogo + "118 FPS" (kStatsW x kFooterH).
bool Stats(const std::wstring& fps, const std::wstring& clock, float s, Image* out);
// Aviso: "rotulo: " normal + estado em negrito, com o ponto roxo.
bool Notice(const std::wstring& label, const std::wstring& state, float s, Image* out);
// Posicao da linha de FPS dentro do painel (base).
inline float StatsY() { return kPanelH - kFooterH; }
// Altura disponivel para grupos e linhas (base).
float BodySpace();

// Separa "Rotulo: ESTADO" no ultimo ": " (sem ": " tudo vira rotulo).
inline void SplitNotice(const std::wstring& text, std::wstring* label, std::wstring* state) {
    size_t p = text.rfind(L": ");
    if (p == std::wstring::npos) {
        *label = text;
        state->clear();
        return;
    }
    *label = text.substr(0, p + 2);
    *state = text.substr(p + 2);
}

// Texto Latin-1 (o dos itens) para UTF-16.
inline std::wstring Widen(const std::string& s) {
    std::wstring w;
    w.reserve(s.size());
    for (unsigned char c : s) w.push_back(static_cast<wchar_t>(c));
    return w;
}

}  // namespace overlay_draw
}  // namespace sr2fix
