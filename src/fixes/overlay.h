#pragma once
// Overlay do SR2Fix: avisos curtos na tela quando um atalho alterna algo e um painel com as funcoes do fix, que
// abre com F4 (ou Back + D-pad para baixo no controle), mostra o estado de cada uma e muda os valores gravando so a
// chave alterada no sr2fix.ini (a releitura do ini aplica na hora quando o modulo permite).
#include <d3d9.h>
#include <windows.h>

#include <cstdint>
#include <string>

namespace sr2fix {
struct Config;
namespace overlay {

struct Settings {
    bool enabled = false;
    bool notify = true;
    int key = 0x73;     // F4
    int corner = 0;     // 0 sup. esquerdo, 1 sup. direito, 2 inf. esquerdo, 3 inf. direito
    float scale = 1.0f;
    int language = 0;   // ui_lang::Mode: 0 Auto (idioma do Windows), 1 portugues, 2 ingles
};

void Configure(const Settings& s, const std::wstring& iniPath);
// Ini recarregado: avisos, tecla, canto e tamanho valem na hora; ligar/desligar so reabrindo o jogo.
void Reload(const Settings& s);
bool Enabled();
// Precisa de state block (device sem D3DCREATE_PUREDEVICE), como a gradacao de cor.
void AdjustCreateFlags(DWORD* flags);
// Desenha (depois da gradacao de cor e da captura de tela do fix) e le teclado/controle.
void OnPresent(IDirect3DDevice9* dev);
void OnReset();
// Aviso de 2 s na tela (texto Latin-1). Pode ser chamado de qualquer thread.
void Notify(const char* fmt, ...);
// Chamado no desvio do XInputGetState: com o painel aberto, le os botoes de navegacao e os esconde do jogo.
uint16_t FilterPad(unsigned index, uint16_t buttons);

}  // namespace overlay
}  // namespace sr2fix
