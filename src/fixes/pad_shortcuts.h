#pragma once

namespace sr2fix {
namespace pad_shortcuts {

enum Action { kNone = 0, kCameraPreset, kCarCamera, kColor, kOverlay, kActionCount };

struct Settings {
    bool enabled = false;
    // acao de cada direcao do D-pad com Back segurado
    int up = kColor, down = kOverlay, left = kCarCamera, right = kCameraPreset;
};

// Nome no ini (camera, carcamera, color, overlay, none) -> acao; -1 se invalido.
int ParseAction(const char* name);

void Configure(const Settings& s);
// Ini recarregado: novos atalhos (o desvio do XInput so existe se ja estava ligado). false = reiniciar.
bool Reload(const Settings& s);
// Fase 2: hook do XInputGetState do jogo (xinput1_3, pela IAT). Instalado com [Pad] ou [Overlay] ligado.
void Start();
// true uma vez por acionamento do atalho (os modulos consultam no lugar da tecla).
bool Take(Action a);

}  // namespace pad_shortcuts
}  // namespace sr2fix
