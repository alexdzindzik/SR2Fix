#pragma once
// Retorno automatico da camera no carro ([Camera] CarRecenter).
//
// Depois que o jogador mexe na camera, o jogo a deixa no lugar por um tempo e so entao a leva de volta para tras do
// veiculo. Uma funcao do jogo devolve esse tempo em ms (valores "default_time"/"stationary_time" do camera_free.xtbl
// ou os do proprio veiculo). Aqui ela e desviada: com um veiculo, devolve o nosso tempo; a pe, segue o jogo.
#include <cstddef>
#include <cstdint>

namespace sr2fix {
namespace car_recenter {

enum Mode { kOriginal = 0, kSlow = 1, kNever = 2 };

// Tempo em ms para cada modo; 0 = o do jogo. O jogo compara tempos em uma janela de 900.000.000 ms, entao 1 hora
// (renovada a cada toque na camera) cabe com folga e na pratica e "nunca".
inline int HoldMs(int mode) {
    switch (mode) {
        case kSlow: return 10 * 1000;
        case kNever: return 60 * 60 * 1000;
        default: return 0;
    }
}

// Inicio da funcao do jogo: sub esp,18h / test edi,edi / push esi / jz / mov eax,edi / lea esi,[esp+10h] / call /
// xor ecx,ecx / cmp [edi+4Ch],5 (5 = veiculo). edi = objeto em que o jogador esta, ou 0.
const uint8_t kPattern[] = {0x83, 0xEC, 0x18, 0x85, 0xFF, 0x56, 0x0F, 0x84, 0, 0, 0, 0, 0x8B, 0xC7, 0x8D,
                            0x74, 0x24, 0x10, 0xE8, 0, 0, 0, 0, 0x33, 0xC9, 0x83, 0x7F, 0x4C, 0x05};
const char kMask[] = "xxxxxxxx????xxxxxxx????xxxxxx";
static_assert(sizeof(kMask) - 1 == sizeof(kPattern), "mascara do tamanho do padrao");
const size_t kPrologue = 6;  // sub + test + push: instrucoes inteiras, sem endereco relativo

// Muda o modo (vale na hora). Pode ser chamado antes do Start.
void SetMode(int mode);
// Fase 2: acha a funcao e instala o desvio. Com o modo original a funcao do jogo roda inteira.
void Start();
// Quantas vezes o nosso tempo foi usado no lugar do tempo do jogo.
long Uses();

}  // namespace car_recenter
}  // namespace sr2fix
