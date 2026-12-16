#pragma once
// Regras puras da pasta de arquivos soltos (testaveis sem o jogo).
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace sr2fix {
namespace loose_rules {

// Nome como o jogo pede -> chave do indice: minusculas, '/' vira '\', sem "./" ou ".\" no comeco.
// Retorna "" para caminho absoluto (C:\..., \\servidor, \raiz): esses nunca sao trocados.
inline std::string Key(const char* name) {
    if (!name || !*name) return std::string();
    if (name[0] == '\\' || name[0] == '/' || (name[0] && name[1] == ':')) return std::string();
    while (name[0] == '.' && (name[1] == '\\' || name[1] == '/')) name += 2;
    std::string k;
    for (const char* p = name; *p; ++p) {
        char c = *p == '/' ? '\\' : *p;
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        k += c;
    }
    if (k.find("..") != std::string::npos) return std::string();  // nada de sair da pasta
    return k;
}

inline std::string BaseName(const std::string& k) {
    size_t s = k.rfind('\\');
    return s == std::string::npos ? k : k.substr(s + 1);
}

// Padrao de bytes com coringa (mask '?' = qualquer byte).
inline bool MatchAt(const uint8_t* p, const uint8_t* pat, const char* mask, size_t n) {
    for (size_t i = 0; i < n; ++i)
        if (mask[i] != '?' && p[i] != pat[i]) return false;
    return true;
}

}  // namespace loose_rules
}  // namespace sr2fix
