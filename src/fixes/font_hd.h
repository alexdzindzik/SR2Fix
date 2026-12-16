#pragma once
#include <d3d9.h>

#include <string>

namespace sr2fix {
namespace font_hd {

// Fontes nitidas ([HUD] SharpFonts): as fontes do jogo sao atlases DXT de 512x512 esticados 2x em 1440p e 3x em
// 4K. tools/font_hd.py refaz as letras do proprio jogo em 2x/4x (sr2fix_files\fonts_hd). Aqui, quando o jogo liga
// uma textura cujo conteudo bate (hash) com uma fonte refeita, a placa recebe a versao HD. O layout nao muda (as
// coordenadas das letras sao proporcionais). Qualquer diferenca: fica a textura original.
struct Settings {
    bool enabled = false;  // troca as fontes
    bool diag = false;     // so registra no log como o jogo carrega as texturas de fonte (sem trocar nada)
    int scale = 0;         // 0 = Auto (ver AutoScale), 2 ou 4
    int toggleKey = 0x74;  // F5: liga/desliga ao vivo
};

void Configure(const Settings& s, const std::wstring& gameDir);
void Reload(const Settings& s);
// true se as fontes nitidas podem ligar/desligar com o jogo aberto (SharpFonts=1 ao abrir e fontes geradas).
bool Live();
void OnDeviceCreated(IDirect3DDevice9* dev);

}  // namespace font_hd
}  // namespace sr2fix
