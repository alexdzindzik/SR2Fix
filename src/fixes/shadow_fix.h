#pragma once
#include <d3d9.h>

namespace sr2fix {
namespace shadow_fix {

// Sombras: resolucao do mapa de sombras e filtro. Instala os desvios no device recem-criado.
// anisotropy > 1: filtro anisotropico nas texturas que o jogo filtra com LINEAR ([Draw] Anisotropy).
void Configure(int mapSize, bool pcf, int anisotropy);

// Borda suave ([Shadows] Soft...): shader nosso no lugar do combinador "intz" do jogo. taps: 8, 12 ou 16.
struct SoftSettings {
    bool enabled = false;
    int taps = 12;
    float radius = 1.5f;
    float bias = 0.0002f;
    bool noise = true;
    int toggleKey = 0x75;  // F6
};
void ConfigureSoft(const SoftSettings& s);
void ReloadSoft(const SoftSettings& s);  // ao vivo (ini salvo com o jogo aberto)
void OnDeviceCreated(IDirect3DDevice9* dev);

}  // namespace shadow_fix
}  // namespace sr2fix
