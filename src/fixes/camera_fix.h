#pragma once

namespace sr2fix {
namespace camera_fix {

struct Settings {
    bool enabled = false;
    int toggleKey = 0x78;  // F9
    int startPreset = 0;   // 0 original, 1 longe, 2 ombro direito, 3 ombro esquerdo
    float farDistance = 1.4f, farFov = 10.0f;
    float shoulderOffset = 0.6f, shoulderDistance = 0.8f, shoulderHeight = -0.1f;
    bool shoulderSprintReturn = true;  // correndo, o ombro da lugar a camera original
    float fov = 0.0f;                  // graus somados a todos os presets, a pe e no carro
    int carRecenter = 0;               // car_recenter::Mode: 0 do jogo, 1 demora mais, 2 nunca
    bool carSlideCamera = true;    // giro da camera no freio de mao (false = sem)
    // Camera de carro estilo GTA 4: mais longe, mais baixa e com mais horizonte. CarStyle 0 original, 1 GTA 4.
    int carStyle = 0;
    int carToggleKey = 0x77;  // F8
    float carDistance = 1.2f, carPitch = 0.4f, carHeight = 0.3f, carFov = 5.0f;
    // Tremida leve no carro em alta velocidade: comeca em shakeStart, maxima em shakeFull (km/h); amplitude em metros
    // no ponto de mira.
    bool shake = false;
    float shakeStart = 90.0f, shakeFull = 170.0f, shakeAmount = 0.05f;
};

// Camera a pe com presets: acha a lista de submodos da camera (camera_free.xtbl ja carregado) na memoria do
// exe por padrao e altera distancia, FOV, ombro e altura dos submodos a pe. A tecla troca o preset.
void Configure(const Settings& s);
// Ini recarregado com o jogo aberto: novos valores dos presets e da tremida, reaplicados na hora.
// false = precisa reiniciar (a camera estava desligada).
bool Reload(const Settings& s);
// Fase 2: inicia a thread que acha a lista e atende a tecla.
void Start();
// A cada quadro (Present): mede a velocidade e aplica a tremida.
void OnFrame();

}  // namespace camera_fix
}  // namespace sr2fix
