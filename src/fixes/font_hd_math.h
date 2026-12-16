#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace sr2fix {
namespace font_hd {

// Cabecalho de um .sr2font (gerado por tools/font_hd.py a partir das fontes do proprio jogo):
//   'S2FT', versao 1, hash FNV-1a 64 do nivel 0 da textura original (os bytes DXT que o jogo envia), fourcc da
//   original (DXT3/DXT5), largura/altura originais, escala, largura/altura HD, niveis; depois os niveis em DXT5.
#pragma pack(push, 1)
struct FileHeader {
    char magic[4];
    uint32_t version;
    uint64_t srcHash;
    char srcFourCC[4];
    uint32_t srcW, srcH, scale, w, h, levels;
};
#pragma pack(pop)
static_assert(sizeof(FileHeader) == 44, "cabecalho do .sr2font");

inline uint32_t FourCC(const char c[4]) {
    return static_cast<uint32_t>(static_cast<uint8_t>(c[0])) | (static_cast<uint32_t>(static_cast<uint8_t>(c[1])) << 8) |
           (static_cast<uint32_t>(static_cast<uint8_t>(c[2])) << 16) | (static_cast<uint32_t>(static_cast<uint8_t>(c[3])) << 24);
}

// Bytes de um nivel DXT (blocos 4x4 de 16 bytes).
inline uint64_t DxtLevelBytes(uint32_t w, uint32_t h) {
    uint64_t bw = (w + 3) / 4, bh = (h + 3) / 4;
    return bw * bh * 16;
}

// Confere o cabecalho e o tamanho total do arquivo. Rejeita qualquer coisa fora do esperado (o jogo fica com a
// fonte original).
inline bool ValidHeader(const FileHeader& h, uint64_t fileSize) {
    if (std::memcmp(h.magic, "S2FT", 4) != 0 || h.version != 1) return false;
    uint32_t src = FourCC(h.srcFourCC);
    if (src != FourCC("DXT3") && src != FourCC("DXT5")) return false;
    if (h.scale != 2 && h.scale != 4) return false;
    if (h.srcW < 4 || h.srcH < 4 || h.srcW > 1024 || h.srcH > 1024) return false;
    if (h.w != h.srcW * h.scale || h.h != h.srcH * h.scale) return false;
    if (h.levels < 1 || h.levels > 3) return false;
    uint64_t need = sizeof(FileHeader);
    uint32_t w = h.w, hh = h.h;
    for (uint32_t i = 0; i < h.levels; ++i) {
        need += DxtLevelBytes(w, hh);
        w = w > 1 ? w / 2 : 1;
        hh = hh > 1 ? hh / 2 : 1;
    }
    return need == fileSize;
}

// Escala usada: 4 quando a tela tem mais de 1440 linhas (4K) e o processo tem 4 GB de espaco (GOG); senao 2
// (1440p: a textura 2x fica do tamanho da letra na tela; Steam: 2 GB de espaco, sem folga). Um numero no ini vale.
inline int AutoScale(int configured, unsigned backbufferHeight, unsigned long long totalVirtualMb) {
    if (configured == 2 || configured == 4) return configured;
    if (backbufferHeight > 1440 && totalVirtualMb > 3072) return 4;
    return 2;
}

}  // namespace font_hd
}  // namespace sr2fix
