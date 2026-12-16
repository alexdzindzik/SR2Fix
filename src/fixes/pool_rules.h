#pragma once
// Pools de memoria do jogo (logica pura, testada em unit_tests).
//
// O exe traz RTTI das classes de pool (".?AVmempool@@", ".?AVvirtual_mempool@@"...). Cadeia, sem endereco fixo:
//   nome da classe -> TypeDescriptor (nome - 8) -> CompleteObjectLocator {0, 0, cd, &TypeDescriptor, ...}
//   -> ponteiro para o COL guardado logo antes da vtable -> vtable.
// Cada objeto de pool comeca com a vtable e tem o nome (char[40]) em +0x0C. Na vtable: [3] = bytes livres,
// [5] = tamanho total (getters curtos, conferidos antes de chamar).
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace sr2fix {
namespace pool_rules {

const size_t kNameOffset = 0x0C, kNameLen = 40, kFreeSlot = 3, kTotalSlot = 5;

// Nome de pool plausivel: ASCII imprimivel, terminado em zero dentro de kNameLen, nao vazio.
inline bool ValidName(const char* p) {
    size_t i = 0;
    for (; i < kNameLen && p[i]; ++i)
        if (static_cast<unsigned char>(p[i]) < 32 || static_cast<unsigned char>(p[i]) > 126) return false;
    return i > 0 && i < kNameLen;
}

// Getter curto e seguro de chamar de outra thread: so le campos de ecx (mov/sub/imul/add) e retorna, sem call,
// jmp ou escrita em memoria. Aceita os formatos vistos no jogo, ex.: 8B 41 3C C3 / 8B 51 44 8B 41 3C 2B C2 C3.
inline bool IsSimpleGetter(const uint8_t* f, size_t maxLen = 24) {
    size_t i = 0;
    while (i < maxLen) {
        uint8_t op = f[i];
        if (op == 0xC3) return i > 0;
        if (op == 0x8B && i + 2 < maxLen && (f[i + 1] & 0xC0) == 0x40 && (f[i + 1] & 7) == 1) {  // mov r,[ecx+d8]
            i += 3;
        } else if ((op == 0x2B || op == 0x03) && (f[i + 1] & 0xC0) == 0xC0) {  // sub/add r,r
            i += 2;
        } else if (op == 0x0F && f[i + 1] == 0xAF && (f[i + 2] & 0xC0) == 0x40 && (f[i + 2] & 7) == 1) {  // imul r,[ecx+d8]
            i += 4;
        } else {
            return false;
        }
    }
    return false;
}

// Procura o TypeDescriptor referenciado por um COL valido: devolve a posicao do COL no buffer ou SIZE_MAX.
inline size_t FindCol(const uint8_t* buf, size_t size, uint32_t typeDescVa) {
    for (size_t o = 0; o + 20 <= size; o += 4) {
        uint32_t v[4];
        std::memcpy(v, buf + o, sizeof(v));
        if (v[0] == 0 && v[1] == 0 && v[3] == typeDescVa) return o;  // signature 0, offset 0 (classe principal)
    }
    return SIZE_MAX;
}

struct Usage {
    uint32_t used = 0, total = 0, peak = 0;
};

// Percentual inteiro de uso (0..100).
inline int Percent(uint32_t used, uint32_t total) {
    if (!total) return 0;
    uint64_t p = static_cast<uint64_t>(used) * 100 / total;
    return p > 100 ? 100 : static_cast<int>(p);
}

// Avisos do proprio jogo: o texto do aviso e passado com "push imm32" logo antes de "call rel32" para a funcao
// que formata a mensagem. Procura em code (mapeado em base) os "push strVa / call X" e devolve X em *target.
// Todas as referencias precisam chamar a mesma funcao; devolve quantas achou (0 = nenhuma ou desencontradas).
inline int CallAfterPush(const uint8_t* code, size_t size, uint32_t base, uint32_t strVa, uint32_t* target) {
    int hits = 0;
    uint32_t t = 0;
    for (size_t o = 0; o + 10 <= size; ++o) {
        if (code[o] != 0x68 || code[o + 5] != 0xE8) continue;
        uint32_t imm;
        int32_t rel;
        std::memcpy(&imm, code + o + 1, 4);
        if (imm != strVa) continue;
        std::memcpy(&rel, code + o + 6, 4);
        uint32_t dst = base + static_cast<uint32_t>(o) + 10 + static_cast<uint32_t>(rel);
        if (hits && dst != t) return 0;
        t = dst;
        ++hits;
    }
    if (hits) *target = t;
    return hits;
}

// Quantos bytes do inicio da funcao podem ser copiados para o trampolim (instrucoes inteiras, sem endereco
// relativo, >= 5). Formatos vistos no jogo:
//   6A ib / 68 id                       (push ib / push id: prologo SEH do printf da CRT)      -> 7
//   8B 4C 24 04 / 8D 44 24 08           (mov ecx,[esp+4] / lea eax,[esp+8]: funcao de erro)   -> 8
// 0 = formato desconhecido, nao desviar.
inline size_t PrologueLen(const uint8_t* f) {
    if (f[0] == 0x6A && f[2] == 0x68) return 7;
    const uint8_t err[] = {0x8B, 0x4C, 0x24, 0x04, 0x8D, 0x44, 0x24, 0x08};
    if (std::memcmp(f, err, sizeof(err)) == 0) return 8;
    return 0;
}

// Mensagem de pool que vale registrar (o printf do jogo tambem imprime outras coisas).
inline bool IsPoolMessage(const char* fmt) {
    return std::strstr(fmt, "empool") != nullptr || std::strstr(fmt, "out of memory") != nullptr ||
           std::strstr(fmt, "not large enough") != nullptr;
}

}  // namespace pool_rules
}  // namespace sr2fix
