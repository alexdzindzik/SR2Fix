#pragma once
// Itens do painel do overlay e a montagem da vista que o overlay_draw desenha (usado pelo jogo e pela previa).
#include <cstdlib>
#include <string>
#include <vector>

#include "fixes/overlay_draw.h"
#include "fixes/overlay_menu.h"

namespace sr2fix {
namespace overlay_items {

using overlay_menu::Item;
using overlay_menu::Kind;
using overlay_menu::Live;

// Itens do painel. Textos em Latin-1 (convertidos com overlay_draw::Widen).
inline const std::vector<Item>& Items() {
    static const std::vector<Item> items = {
        // pagina, rotulo, secao, chave, tipo, padrao, escolhas, min, max, passo, quando vale[, grupo que comeca]
        {"Imagem", "Fontes n\xEDtidas do HUD", "HUD", "SharpFonts", Kind::Bool, "0", nullptr, 0, 0, 0, Live::IfFonts, "HUD E COR"},
        {"Imagem", "Cor estilo SR1", "Color", "Enabled", Kind::Bool, "0", nullptr, 0, 0, 0, Live::IfColor},
        {"Imagem", "For\xE7" "a da cor", "Color", "Strength", Kind::Range, "1.0", nullptr, 0.0f, 1.0f, 0.1f, Live::IfColor},
        {"Imagem", "Satura\xE7\xE3o da cor", "Color", "Saturation", Kind::Range, "1.25", nullptr, 0.5f, 2.0f, 0.05f, Live::IfColor},
        {"Imagem", "Grada\xE7\xE3o da noite", "Night", "Grade", Kind::Bool, "0", nullptr, 0, 0, 0, Live::IfColor, "NOITE"},
        {"Imagem", "For\xE7" "a da grada\xE7\xE3o da noite", "Night", "GradeStrength", Kind::Range, "1.0", nullptr, 0.0f, 1.0f, 0.1f, Live::IfColor},
        {"Imagem", "Tabelas da noite (A, B, D)", "Night", "Tables", Kind::Bool, "0", nullptr, 0, 0, 0, Live::Restart},

        {"Sombras e luz", "Borda suave das sombras", "Shadows", "Soft", Kind::Bool, "0", nullptr, 0, 0, 0, Live::Now, "SOMBRAS"},
        {"Sombras e luz", "Leituras da borda", "Shadows", "SoftTaps", Kind::Choice, "12", "8|12|16", 0, 0, 0, Live::Now},
        {"Sombras e luz", "Raio da borda", "Shadows", "SoftRadius", Kind::Range, "1.5", nullptr, 0.5f, 4.0f, 0.25f, Live::Now},
        {"Sombras e luz", "Dist\xE2ncia das sombras", "Draw", "ShadowDistance", Kind::Choice, "0",
         "0:do jogo|125:125 m|250:250 m|400:400 m", 0, 0, 0, Live::Now},
        {"Sombras e luz", "Mapa de sombras", "Shadows", "MapSize", Kind::Choice, "Auto", "Auto|2048|4096", 0, 0, 0, Live::Restart},
        {"Sombras e luz", "Oclus\xE3o ambiente (SSAO)", "SSAO", "Enabled", Kind::Bool, "1", nullptr, 0, 0, 0, Live::Now, "OCLUS\xC3O AMBIENTE"},
        {"Sombras e luz", "For\xE7" "a do SSAO", "SSAO", "Strength", Kind::Range, "1.0", nullptr, 0.0f, 1.0f, 0.1f, Live::Now},

        {"C\xE2mera", "C\xE2mera do carro estilo GTA 4", "Camera", "CarStyle", Kind::Bool, "1", nullptr, 0, 0, 0, Live::Now, "C\xC2MERA"},
        {"C\xE2mera", "Tremida em alta velocidade", "Camera", "Shake", Kind::Bool, "1", nullptr, 0, 0, 0, Live::Now},
        {"C\xE2mera", "C\xE2mera a p\xE9 ao abrir", "Camera", "StartPreset", Kind::Choice, "0",
         "0:original|1:longe|2:ombro direito|3:ombro esquerdo", 0, 0, 0, Live::Restart},
        {"C\xE2mera", "Ombro volta ao normal correndo", "Camera", "ShoulderSprintReturn", Kind::Bool, "1", nullptr, 0, 0, 0, Live::Now},
        {"C\xE2mera", "Campo de vis\xE3o (FOV)", "Camera", "Fov", Kind::Range, "0", nullptr, -20.0f, 40.0f, 5.0f, Live::Now},
        {"C\xE2mera", "C\xE2mera do carro volta sozinha", "Camera", "CarRecenter", Kind::Choice, "0",
         "0:do jogo|1:demora mais|2:nunca", 0, 0, 0, Live::Now},
        {"C\xE2mera", "Giro no freio de m\xE3o", "Camera", "CarSlideCamera", Kind::Bool, "1", nullptr, 0, 0, 0, Live::Now},

        {"Efeitos", "Blur de tela cheia", "PostFX", "Blur", Kind::Bool, "1", nullptr, 0, 0, 0, Live::Now, "EFEITOS DO JOGO"},
        {"Efeitos", "For\xE7" "a do bloom (%)", "PostFX", "BloomStrength", Kind::Range, "100", nullptr, 0.0f, 100.0f, 10.0f, Live::Now},
        {"Efeitos", "Faixas pretas nas cutscenes", "Cutscene", "Letterbox", Kind::Bool, "1", nullptr, 0, 0, 0, Live::Now},

        {"Desempenho", "Limite de FPS", "FrameLimit", "Enabled", Kind::Bool, "1", nullptr, 0, 0, 0, Live::IfLimiter, "QUADROS"},
        {"Desempenho", "FPS m\xE1ximo", "FrameLimit", "Fps", Kind::Choice, "60", "30|60|120|144", 0, 0, 0, Live::IfLimiter},
        {"Desempenho", "Detalhe m\xE1ximo dos modelos", "Draw", "MaxDetail", Kind::Bool, "0", nullptr, 0, 0, 0, Live::Now, "DETALHE E ABERTURA"},
        {"Desempenho", "Tabelas de LOD maiores", "Draw", "Tables", Kind::Bool, "1", nullptr, 0, 0, 0, Live::Restart},
        {"Desempenho", "Pular v\xED" "deos de abertura", "Startup", "SkipIntro", Kind::Bool, "1", nullptr, 0, 0, 0, Live::Restart},

        {"Painel", "Avisos na tela", "Overlay", "Notify", Kind::Bool, "1", nullptr, 0, 0, 0, Live::Now, "AVISOS E POSI\xC7\xC3O"},
        {"Painel", "Canto do painel", "Overlay", "Corner", Kind::Choice, "TopLeft",
         "TopLeft:superior esquerdo|TopRight:superior direito|BottomLeft:inferior esquerdo|BottomRight:inferior direito",
         0, 0, 0, Live::Now},
        {"Painel", "Tamanho do painel", "Overlay", "Scale", Kind::Range, "1.0", nullptr, 0.75f, 2.0f, 0.25f, Live::Now},
        {"Painel", "Idioma (Language)", "Overlay", "Language", Kind::Choice, "Auto", "Auto:autom\xE1tico|pt-BR:Portugu\xEAs|en:English", 0, 0, 0, Live::Now},
    };
    return items;
}

// Lista com todos os valores numericos.
inline bool NumericChoices(const Item& it) {
    std::vector<overlay_menu::Choice> cs = overlay_menu::Choices(it);
    if (cs.empty()) return false;
    for (const auto& c : cs) {
        char* end = nullptr;
        std::strtod(c.value.c_str(), &end);
        if (c.value.empty() || *end) return false;
    }
    return true;
}

// Vista da pagina atual. liveNow(item) diz se a mudanca vale na hora.
template <class LiveFn>
overlay_draw::Panel MakeView(const std::vector<Item>& items, const overlay_menu::Values& v, const overlay_menu::State& st,
                             LiveFn liveNow) {
    overlay_draw::Panel p;
    for (const std::string& name : overlay_menu::Pages(items)) {
        std::wstring up = overlay_draw::Widen(ui_lang::T(name.c_str()));
        for (wchar_t& c : up) {
            if (c >= L'a' && c <= L'z') c = static_cast<wchar_t>(c - 32);
            else if (c >= 0xE0 && c <= 0xFE && c != 0xF7) c = static_cast<wchar_t>(c - 32);  // acentos Latin-1
        }
        p.tabs.push_back(up);
    }
    p.activeTab = st.page;
    std::vector<size_t> rows = overlay_menu::Rows(items, st.page);
    for (size_t r = 0; r < rows.size(); ++r) {
        const Item& it = items[rows[r]];
        overlay_draw::Row row;
        row.label = overlay_draw::Widen(ui_lang::T(it.label));
        row.reopen = !liveNow(it);
        row.selected = static_cast<int>(r) == st.row;
        row.value = overlay_draw::Widen(overlay_menu::Display(it, v));
        if (it.kind == Kind::Bool) {
            row.type = overlay_draw::RowType::Toggle;
            row.on = overlay_menu::Truthy(overlay_menu::Raw(it, v));
        } else if (it.kind == Kind::Range) {
            row.type = overlay_draw::RowType::Slider;
            float x = static_cast<float>(std::atof(overlay_menu::Raw(it, v).c_str()));
            row.frac = it.hi > it.lo ? (x - it.lo) / (it.hi - it.lo) : 0.0f;
        } else {
            row.type = overlay_draw::RowType::Stepper;  // listas: seletor com setas
        }
        if (it.group) row.group = overlay_draw::Widen(ui_lang::T(it.group));
        p.rows.push_back(row);
    }
    return p;
}

}  // namespace overlay_items
}  // namespace sr2fix
