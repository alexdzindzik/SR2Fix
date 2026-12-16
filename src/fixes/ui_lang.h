#pragma once
// Idioma dos textos na tela (painel e avisos): [Overlay] Language = Auto, pt-BR ou en. O texto em portugues (Latin-1)
// e a chave; T() devolve a traducao quando o idioma e ingles. O log continua em portugues.
#include <windows.h>

#include <cstring>

namespace sr2fix {
namespace ui_lang {

enum Mode { kAuto = 0, kPt = 1, kEn = 2 };

struct Pair {
    const char* pt;
    const char* en;
};

inline const Pair* Table(size_t* n) {
    static const Pair t[] = {
        {"Imagem", "Image"},
        {"Sombras e luz", "Shadows"},
        {"C\xE2mera", "Camera"},
        {"Efeitos", "Effects"},
        {"Desempenho", "Performance"},
        {"Painel", "Panel"},
        {"Fontes n\xEDtidas do HUD", "Sharp HUD fonts"},
        {"Cor estilo SR1", "SR1-style color"},
        {"For\xE7" "a da cor", "Color strength"},
        {"Satura\xE7\xE3o da cor", "Color saturation"},
        {"Grada\xE7\xE3o da noite", "Night color grading"},
        {"For\xE7" "a da grada\xE7\xE3o da noite", "Night grading strength"},
        {"Tabelas da noite (A, B, D)", "Night tables (A, B, D)"},
        {"Borda suave das sombras", "Soft shadow edges"},
        {"Leituras da borda", "Edge samples"},
        {"Raio da borda", "Edge radius"},
        {"Dist\xE2ncia das sombras", "Shadow distance"},
        {"Mapa de sombras", "Shadow map"},
        {"Oclus\xE3o ambiente (SSAO)", "Ambient occlusion (SSAO)"},
        {"For\xE7" "a do SSAO", "SSAO strength"},
        {"C\xE2mera do carro estilo GTA 4", "GTA 4 style car camera"},
        {"Tremida em alta velocidade", "High-speed camera shake"},
        {"C\xE2mera a p\xE9 ao abrir", "On-foot camera at startup"},
        {"Ombro volta ao normal correndo", "Reset shoulder when sprinting"},
        {"Campo de vis\xE3o (FOV)", "Field of view (FOV)"},
        {"C\xE2mera do carro volta sozinha", "Car camera auto-center"},
        {"Giro no freio de m\xE3o", "Handbrake camera swing"},
        {"Blur de tela cheia", "Full-screen blur"},
        {"For\xE7" "a do bloom (%)", "Bloom strength (%)"},
        {"Faixas pretas nas cutscenes", "Black bars in cutscenes"},
        {"Limite de FPS", "FPS limit"},
        {"FPS m\xE1ximo", "Maximum FPS"},
        {"Detalhe m\xE1ximo dos modelos", "Maximum model detail"},
        {"Tabelas de LOD maiores", "Extended LOD tables"},
        {"Pular v\xED" "deos de abertura", "Skip intro videos"},
        {"Avisos na tela", "On-screen notices"},
        {"Canto do painel", "Panel corner"},
        {"Tamanho do painel", "Panel size"},
        {"Idioma (Language)", "Language (Idioma)"},
        {"HUD E COR", "HUD AND COLOR"},
        {"NOITE", "NIGHT"},
        {"SOMBRAS", "SHADOWS"},
        {"OCLUS\xC3O AMBIENTE", "AMBIENT OCCLUSION"},
        {"C\xC2MERA", "CAMERA"},
        {"EFEITOS DO JOGO", "GAME EFFECTS"},
        {"QUADROS", "FRAME RATE"},
        {"DETALHE E ABERTURA", "DETAIL AND STARTUP"},
        {"AVISOS E POSI\xC7\xC3O", "NOTICES AND LAYOUT"},
        {"do jogo", "game default"},
        {"original", "original"},
        {"longe", "far"},
        {"ombro direito", "right shoulder"},
        {"ombro esquerdo", "left shoulder"},
        {"demora mais", "slower"},
        {"nunca", "never"},
        {"superior esquerdo", "top left"},
        {"superior direito", "top right"},
        {"inferior esquerdo", "bottom left"},
        {"inferior direito", "bottom right"},
        {"autom\xE1tico", "automatic"},
        {"LIGADO", "ON"},
        {"DESLIGADO", "OFF"},
        {"LIGADA", "ON"},
        {"DESLIGADA", "OFF"},
        {"ORIGINAL", "ORIGINAL"},
        {"AUMENTADA", "EXTENDED"},
        {"N\xCDTIDAS", "SHARP"},
        {"DO JOGO", "GAME DEFAULT"},
        {"(ao reabrir)", "(after restart)"},
        {"Navegar Abas", "Tabs"},
        {"Selecionar", "Select"},
        {"Confirmar", "Confirm"},
        {"Fechar", "Close"},
        {"C\xE2mera a p\xE9: %s", "On-foot camera: %s"},
        {"C\xE2mera do carro: %s", "Car camera: %s"},
        {"Cor: %s", "Color: %s"},
        {"Cor e noite: %s", "Color and night: %s"},
        {"Dist\xE2ncia de desenho: %s", "Draw distance: %s"},
        {"Fontes do HUD: %s", "HUD fonts: %s"},
        {"Detalhe m\xE1ximo dos modelos: %s", "Maximum model detail: %s"},
        {"Borda suave das sombras: %s", "Soft shadow edges: %s"},
        {"Painel: N\xC3O GRAVADO (veja o log)", "Panel: NOT SAVED (see the log)"},
    };
    *n = sizeof(t) / sizeof(t[0]);
    return t;
}

// Traducao, ou nullptr se o texto nao estiver na tabela.
inline const char* FindEn(const char* pt) {
    size_t n;
    const Pair* t = Table(&n);
    for (size_t i = 0; i < n; ++i)
        if (std::strcmp(t[i].pt, pt) == 0) return t[i].en;
    return nullptr;
}

// Auto: portugues se o Windows estiver em portugues; ingles em qualquer outro idioma.
inline bool Resolve(int mode, LANGID windows) {
    return mode == kEn || (mode == kAuto && PRIMARYLANGID(windows) != LANG_PORTUGUESE);
}

// Trocado pela thread que rele o ini e pela do painel.
inline volatile LONG g_english = 0;
inline bool English() { return g_english != 0; }
inline void Set(int mode) { InterlockedExchange(&g_english, Resolve(mode, GetUserDefaultUILanguage()) ? 1 : 0); }

inline const char* T(const char* pt) {
    const char* en = English() ? FindEn(pt) : nullptr;
    return en ? en : pt;
}

}  // namespace ui_lang
}  // namespace sr2fix
