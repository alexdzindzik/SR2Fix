#pragma once
// Efeitos de tela: [PostFX] Blur, [PostFX] BloomStrength e [Cutscene] Letterbox. Estudo em
// research/plano-blur-bloom-letterbox.md. Com os tres no padrao o resultado e o do jogo original.
#include <d3d9.h>

#include <cstddef>
#include <cstdint>

#include "fixes/shadow_soft_math.h"

namespace sr2fix {
namespace post_fx {

struct Settings {
    bool blur = true;         // false: pula o blur de tela cheia
    int bloomStrength = 100;  // 0..100 %
    bool letterbox = true;    // false: nao desenha as faixas pretas das cutscenes
};

// Teste da opcao "Blur" do menu de video, antes do passe: cmp byte [opcao],0 / je (pula o passe) / mov edx,[esp+19Ch] /
// cmp byte [edx+1],0 / je.
const uint8_t kBlurPattern[] = {0x80, 0x3D, 0, 0, 0, 0, 0x00, 0x0F, 0x84, 0, 0, 0, 0, 0x8B, 0x94,
                                0x24, 0x9C, 0x01, 0x00, 0x00, 0x80, 0x7A, 0x01, 0x00, 0x0F, 0x84};
const char kBlurMask[] = "xx????xxx????xxxxxxxxxxxxx";
static_assert(sizeof(kBlurMask) - 1 == sizeof(kBlurPattern), "mascara do tamanho do padrao");
const size_t kBlurOperand = 2;  // endereco da opcao dentro da instrucao
const size_t kBlurCmpLen = 7;   // tamanho do cmp, trocado por call + 2 nops

// Inicio da funcao que desenha as faixas: mov eax,[estado] / sub esp,18h / cmp eax,-1 / push ebx,esi,edi / jle /
// cmp [eax*4+tabela],5 / jne / fldz / fld [opacidade]. Sem argumentos nem valor de retorno.
const uint8_t kBarsPattern[] = {0xA1, 0, 0, 0, 0, 0x83, 0xEC, 0x18, 0x83, 0xF8, 0xFF, 0x53, 0x56, 0x57, 0x0F, 0x8E, 0, 0, 0,
                                0, 0x83, 0x3C, 0x85, 0, 0, 0, 0, 0x05, 0x0F, 0x85, 0, 0, 0, 0, 0xD9, 0xEE, 0xD9, 0x05};
const char kBarsMask[] = "x????xxxxxxxxxxx????xxx????xxx????xxxx";
static_assert(sizeof(kBarsMask) - 1 == sizeof(kBarsPattern), "mascara do tamanho do padrao");
const size_t kBarsPrologue = 5;  // mov eax,[endereco absoluto]

// Pixel shader de hdr_bloom_glow_composite.fxo_pc (patch.vpp_pc), reconhecido pelo bytecode inteiro.
const uint32_t kCompositeBytes = 440;
const uint64_t kCompositeFnv = 0x6d12e715ac5b83ccull;

inline bool IsGameComposite(const uint32_t* fn) {
    if (!fn || fn[0] != 0xFFFF0300u) return false;  // ps_3_0
    uint32_t n = shadow_soft::ShaderBytes(fn, kCompositeBytes / 4 + 1);
    return n == kCompositeBytes && shadow_soft::Fnv1a64(reinterpret_cast<const uint8_t*>(fn), n) == kCompositeFnv;
}

void Configure(const Settings& s);
void Reload(const Settings& s);  // ao vivo
void Start();                    // fase 2: acha o blur e as faixas e instala os desvios
void OnDeviceCreated(IDirect3DDevice9* dev);  // bloom

}  // namespace post_fx
}  // namespace sr2fix
