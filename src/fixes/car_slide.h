#pragma once
// Giro da camera no freio de mao ([Camera] CarSlideCamera). Estudo em research/camera-freio-de-mao.md.
//
// Com o veiculo derrapando no freio de mao (byte +174h do estado dele) o jogo gira a camera por cerca de 3 s (registro
// "Powerslide"). So o teste desse byte e trocado: com a opcao desligada a camera segue pelo caminho normal, como se o
// carro nao derrapasse. A fisica e o giro do nitro nao mudam.
#include <cstddef>
#include <cstdint>

namespace sr2fix {
namespace car_slide {

// cmp byte [eax+174h],0 / je / mov eax,[edi+84E4h] (info do veiculo) / add eax,454h (Powerslide) / push ecx / call
const uint8_t kPattern[] = {0x80, 0xB8, 0x74, 0x01, 0x00, 0x00, 0x00, 0x0F, 0x84, 0,    0,    0,    0,
                            0x8B, 0x87, 0xE4, 0x84, 0x00, 0x00, 0x05, 0x54, 0x04, 0x00, 0x00, 0x51, 0xE8};
const char kMask[] = "xxxxxxxxx????xxxxxxxxxxxxx";
static_assert(sizeof(kMask) - 1 == sizeof(kPattern), "mascara do tamanho do padrao");
const size_t kCmpLen = 7;  // tamanho do cmp, trocado por call + 2 nops

void SetEnabled(bool gameSwing);  // true = como no jogo. Vale na hora; pode ser chamado antes do Start.
void Start();                     // fase 2: acha o teste e instala o desvio

}  // namespace car_slide
}  // namespace sr2fix
