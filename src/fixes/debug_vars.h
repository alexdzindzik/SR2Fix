#pragma once
// Variaveis internas do jogo achadas pela tabela de variaveis de debug dos desenvolvedores (logica pura,
// testada em unit_tests). A tabela tem entradas de 3 dwords: {ponteiro para o nome, funcao "setter", tipo}.
// Para tipo 2 (float) o setter e:  mov eax,[esp+4] / fld dword [eax+8] / fstp dword [ENDERECO] / ret
// e o ENDERECO e a variavel global que o jogo usa. Nada de endereco fixo: tudo sai do nome.
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace sr2fix {
namespace debug_vars {

const uint32_t kTypeFloat = 2;

// Le o endereco gravado por um setter de float. false se os bytes nao forem exatamente esse formato.
inline bool ParseFloatSetter(const uint8_t* p, size_t avail, uint32_t* addr) {
    static const uint8_t head[] = {0x8B, 0x44, 0x24, 0x04, 0xD9, 0x40, 0x08, 0xD9, 0x1D};
    if (avail < sizeof(head) + 5) return false;
    if (std::memcmp(p, head, sizeof(head)) != 0 || p[sizeof(head) + 4] != 0xC3) return false;
    std::memcpy(addr, p + sizeof(head), 4);
    return true;
}

// Procura "name\0" (com \0 antes, para nao pegar o fim de outro texto) em buf (mapeado em base).
// Devolve o endereco virtual, ou 0 se nao achar ou se houver mais de uma copia.
inline uint32_t FindString(const uint8_t* buf, size_t size, uint32_t base, const char* name) {
    size_t n = std::strlen(name) + 1;
    uint32_t found = 0;
    int hits = 0;
    for (size_t i = 1; i + n <= size; ++i) {
        if (buf[i] != static_cast<uint8_t>(name[0]) || buf[i - 1] != 0) continue;
        if (std::memcmp(buf + i, name, n) == 0) {
            found = base + static_cast<uint32_t>(i);
            ++hits;
        }
    }
    return hits == 1 ? found : 0;
}

// Procura a entrada da tabela {nameAddr, setter, type} alinhada em 4 bytes. Devolve o setter, ou 0.
inline uint32_t FindEntry(const uint8_t* buf, size_t size, uint32_t nameAddr, uint32_t type) {
    uint32_t found = 0;
    int hits = 0;
    for (size_t i = 0; i + 12 <= size; i += 4) {
        uint32_t v[3];
        std::memcpy(v, buf + i, 12);
        if (v[0] == nameAddr && v[2] == type && v[1] != 0) {
            found = v[1];
            ++hits;
        }
    }
    return hits == 1 ? found : 0;
}

}  // namespace debug_vars
}  // namespace sr2fix
