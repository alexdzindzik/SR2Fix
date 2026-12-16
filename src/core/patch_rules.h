// Regras puras do nucleo de patch (sem Windows), para os testes unitarios.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace sr2fix {
namespace patch_rules {

// Padrao de bytes com coringa (mask '?' = qualquer byte).
inline bool MatchAt(const uint8_t* p, const uint8_t* pat, const char* mask, size_t n) {
    for (size_t i = 0; i < n; ++i)
        if (mask[i] != '?' && p[i] != pat[i]) return false;
    return true;
}

// Conta as ocorrencias do padrao em [data, data+size) e devolve o deslocamento da ultima (ou size se nenhuma).
// Um patch so e aplicado quando a contagem e exatamente 1: zero = exe diferente, duas ou mais = assinatura ambigua.
inline size_t FindAll(const uint8_t* data, size_t size, const uint8_t* pat, const char* mask, size_t n, int* hits) {
    size_t last = size;
    for (size_t i = 0; i + n <= size; ++i)
        if (MatchAt(data + i, pat, mask, n)) last = i, ++*hits;
    return last;
}

// Dois intervalos [a, a+an) e [b, b+bn) se sobrepoem?
inline bool Overlaps(uintptr_t a, size_t an, uintptr_t b, size_t bn) { return a < b + bn && b < a + an; }

// "E8 01 02" para o log. Corta com "..." se nao couber.
inline void Hex(const uint8_t* p, size_t n, char* out, size_t cap) {
    size_t o = 0;
    out[0] = 0;
    for (size_t i = 0; i < n; ++i) {
        if (o + 7 >= cap) {
            std::snprintf(out + o, cap - o, "...");
            return;
        }
        o += static_cast<size_t>(std::snprintf(out + o, cap - o, i ? " %02X" : "%02X", p[i]));
    }
}

// Executaveis conhecidos pelo SHA-256 do arquivo. O da Steam com a flag de 4 GB (LAA) gravada tem outro hash; nesse
// caso vale o carimbo de compilacao (as duas lojas distribuem a mesma compilacao, 0x49904C37).
enum class Exe { Unknown, Steam, Gog, SameBuildModified };
constexpr uint32_t kBuildStamp = 0x49904C37;
// Compara dois textos hexadecimais sem diferenciar maiusculas (o nosso SHA-256 sai em maiusculas).
inline bool SameHex(const char* a, const char* b) {
    for (;; ++a, ++b) {
        char x = *a >= 'A' && *a <= 'F' ? static_cast<char>(*a + 32) : *a;
        char y = *b >= 'A' && *b <= 'F' ? static_cast<char>(*b + 32) : *b;
        if (x != y) return false;
        if (!x) return true;
    }
}
inline Exe IdentifyExe(const char* sha256, uint32_t timeDateStamp) {
    if (sha256 && SameHex(sha256, "e20156a08ace802e16ae437db52cdf0870649804f36de543fbca83bf8579cfe8")) return Exe::Steam;
    if (sha256 && SameHex(sha256, "91890deda8c6169b20697fc1a174a1f30347e5e96ed91baaf4e221c8cac1a8e8")) return Exe::Gog;
    return timeDateStamp == kBuildStamp ? Exe::SameBuildModified : Exe::Unknown;
}
inline const char* ExeName(Exe e) {
    switch (e) {
        case Exe::Steam: return "Steam (original)";
        case Exe::Gog: return "GOG (original)";
        case Exe::SameBuildModified: return "mesma compilacao da Steam/GOG, arquivo modificado (ex.: flag de 4 GB)";
        default: return "DESCONHECIDO";
    }
}

}  // namespace patch_rules
}  // namespace sr2fix
