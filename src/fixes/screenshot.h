#pragma once
#include <string>

struct IDirect3DDevice9;

namespace sr2fix {
namespace screenshot {

// Foto da tela tirada de dentro do jogo (backbuffer do Direct3D), para os testes automaticos: funciona com o
// monitor em descanso, quando a captura do Windows sai branca. Pedido: arquivo "sr2fix_shot.req" na pasta do
// jogo com o caminho de saida (.bmp) dentro. O fix grava a foto (metade do tamanho) e apaga o pedido.
void Configure(const std::wstring& gameDir);
// Chamado no Present, depois da gradacao de cor (a foto sai como aparece na tela).
void OnPresent(IDirect3DDevice9* dev);

}  // namespace screenshot
}  // namespace sr2fix
