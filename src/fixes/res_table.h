#pragma once
// Tabela de resolucoes do menu de video (logica pura, testada em unit_tests).
// O jogo tem uma lista fixa de 14 resolucoes: 14 larguras (uint32) seguidas de 14 alturas (uint32),
// de 640x480 ate 2048x1536. Ela e achada por busca de padrao com os proprios valores (nada de endereco fixo).
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace sr2fix {
namespace res_table {

const int kCount = 14;
const uint32_t kWidths[kCount] = {640, 800, 1024, 1280, 1280, 1280, 1280, 1440, 1600, 1680, 1920, 1920, 1920, 2048};
const uint32_t kHeights[kCount] = {480, 600, 768, 720, 800, 960, 1024, 900, 1200, 1050, 1080, 1200, 1440, 1536};

// Padrao de busca: larguras seguidas das alturas, como estao no jogo.
inline void BuildPattern(uint8_t out[kCount * 8]) {
    std::memcpy(out, kWidths, sizeof(kWidths));
    std::memcpy(out + sizeof(kWidths), kHeights, sizeof(kHeights));
}

// Procura o padrao; devolve o numero de ocorrencias e a primeira em *offset.
inline int Find(const uint8_t* data, size_t size, size_t* offset) {
    uint8_t pat[kCount * 8];
    BuildPattern(pat);
    int hits = 0;
    if (size < sizeof(pat)) return 0;
    for (size_t i = 0; i + sizeof(pat) <= size; i += 4) {
        if (std::memcmp(data + i, pat, sizeof(pat)) == 0) {
            if (hits == 0 && offset) *offset = i;
            ++hits;
        }
    }
    return hits;
}

// Qual entrada trocar para incluir w x h: -1 se ja existe; senao a ultima (2048x1536, maior que
// qualquer monitor 16:9 de 1440p e que nem existe como modo de video na maioria das placas).
// A lista continua em ordem crescente quando w e maior que as outras larguras.
inline int SlotFor(const uint32_t* widths, const uint32_t* heights, uint32_t w, uint32_t h) {
    for (int i = 0; i < kCount; ++i)
        if (widths[i] == w && heights[i] == h) return -1;
    return kCount - 1;
}

// Texto do menu. Os rotulos da lista vem de um script Lua da interface (populate_display) com textos fixos
// "640x480" ... "2048x1536"; a entrada trocada continuaria aparecendo como "2048x1536". O texto existe em
// varias copias (bytecode, string do Lua, texto UTF-16 do widget) e e recriado quando a interface recarrega.
// As strings do Lua guardam o tamanho, entao so da para trocar no lugar por um rotulo de 9 caracteres.
const char kOldLabel[] = "2048x1536";

// Troca "2048x1536\0" (ASCII e UTF-16) por label no buffer. Devolve quantas trocou.
inline int ReplaceLabel(uint8_t* buf, size_t size, const char* label) {
    const size_t n = sizeof(kOldLabel) - 1;
    if (std::strlen(label) != n) return 0;
    int count = 0;
    for (size_t i = 0; i + n + 1 <= size; ++i) {
        if (buf[i] != '2') continue;
        if (std::memcmp(buf + i, kOldLabel, n) == 0 && buf[i + n] == 0) {
            std::memcpy(buf + i, label, n);
            ++count;
            continue;
        }
        if (i + 2 * n + 2 > size) continue;
        bool wide = true;
        for (size_t c = 0; c < n && wide; ++c)
            wide = buf[i + 2 * c] == static_cast<uint8_t>(kOldLabel[c]) && buf[i + 2 * c + 1] == 0;
        if (!wide || buf[i + 2 * n] != 0 || buf[i + 2 * n + 1] != 0) continue;
        for (size_t c = 0; c < n; ++c) buf[i + 2 * c] = static_cast<uint8_t>(label[c]);
        ++count;
    }
    return count;
}

}  // namespace res_table
}  // namespace sr2fix
