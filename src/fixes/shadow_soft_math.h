#pragma once
#include <cstddef>
#include <cstdint>

namespace sr2fix {
namespace shadow_soft {

// Bytecode do combinador de sombras "intz" do jogo (shadow_combiner_intz.fxo_pc, de patch.vpp_pc): e o pixel shader
// de tela cheia que aplica o mapa de sombras com 1 leitura projetiva e comparacao da placa (o que esta maquina usa,
// visto no log em 15/12/2026). Reconhecido por tamanho + FNV-1a 64 do bytecode inteiro (versao ate o token final).
const uint32_t kIntzBytes = 976;
const uint64_t kIntzFnv = 0xa8f77aa73697f323ull;

inline uint64_t Fnv1a64(const uint8_t* p, size_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 0x100000001b3ull;
    return h;
}

// Tamanho em bytes de um bytecode de shader D3D9 (sm 2/3): anda pelas instrucoes (comprimento nos bits 24-27,
// comentarios 0xFFFE com o comprimento nos bits 16-30) ate o token final 0x0000FFFF. 0 se nao achar em maxDwords.
inline uint32_t ShaderBytes(const uint32_t* fn, uint32_t maxDwords = 65536) {
    if (!fn || maxDwords < 2) return 0;
    uint32_t i = 1;  // pula o token de versao
    while (i < maxDwords) {
        uint32_t t = fn[i];
        if (t == 0x0000FFFFu) return (i + 1) * 4;
        if ((t & 0xFFFFu) == 0xFFFEu) i += 1 + ((t >> 16) & 0x7FFFu);
        else i += 1 + ((t >> 24) & 0xFu);
    }
    return 0;
}

inline bool IsGameIntzCombiner(const uint32_t* fn) {
    if (!fn || fn[0] != 0xFFFF0300u) return false;  // ps_3_0
    uint32_t n = ShaderBytes(fn, kIntzBytes / 4 + 1);
    return n == kIntzBytes && Fnv1a64(reinterpret_cast<const uint8_t*>(fn), n) == kIntzFnv;
}

// Quantas leituras o shader nosso faz: so 8, 12 ou 16 (uma variante compilada de cada); o resto vira 12.
inline int NormalizeTaps(int taps) { return taps == 8 || taps == 16 ? taps : 12; }

}  // namespace shadow_soft
}  // namespace sr2fix
