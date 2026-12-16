#pragma once
// Troca o valor de UMA chave do sr2fix.ini preservando o resto do texto (comentarios, ordem, finais de linha).
// Logica pura, testada em unit_tests. Usada pelo painel do overlay.
#include <cctype>
#include <string>
#include <vector>

namespace sr2fix {
namespace ini_edit {

inline std::string Trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

inline bool SameText(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
    return true;
}

// [secao] da linha (sem colchetes), ou "" se nao for cabecalho de secao.
inline bool SectionOf(const std::string& line, std::string* name) {
    std::string t = Trim(line);
    if (t.size() < 2 || t.front() != '[') return false;
    size_t close = t.find(']');
    if (close == std::string::npos) return false;
    *name = Trim(t.substr(1, close - 1));
    return true;
}

// Nome da chave de uma linha "chave=valor" (comentarios ';' e '#' nao contam).
inline bool KeyOf(const std::string& line, std::string* key) {
    std::string t = Trim(line);
    if (t.empty() || t[0] == ';' || t[0] == '#' || t[0] == '[') return false;
    size_t eq = t.find('=');
    if (eq == std::string::npos) return false;
    *key = Trim(t.substr(0, eq));
    return !key->empty();
}

// Devolve o texto com "chave=valor" na secao. Se a chave aparece mais de uma vez, todas mudam (o leitor usa a
// ultima). Sem a chave: entra depois da ultima linha nao vazia da secao. Sem a secao: secao nova no fim.
// Mantem o estilo de fim de linha do arquivo (\r\n ou \n) e a grafia original da chave.
inline std::string SetKey(const std::string& text, const std::string& section, const std::string& key,
                          const std::string& value) {
    const std::string eol = text.find("\r\n") != std::string::npos || text.empty() ? "\r\n" : "\n";
    std::vector<std::string> lines;
    size_t p = 0;
    while (p < text.size()) {
        size_t n = text.find('\n', p);
        std::string l = text.substr(p, n == std::string::npos ? std::string::npos : n - p);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        lines.push_back(l);
        if (n == std::string::npos) break;
        p = n + 1;
    }
    bool endsWithEol = !text.empty() && text.back() == '\n';

    bool inSec = false, foundSec = false, replaced = false;
    size_t lastContent = 0;  // ultima linha nao vazia (e nao comentario) da secao
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string name, k;
        if (SectionOf(lines[i], &name)) {
            inSec = SameText(name, section);
            if (inSec) {
                foundSec = true;
                lastContent = i;
            }
            continue;
        }
        if (!inSec) continue;
        if (KeyOf(lines[i], &k)) {
            lastContent = i;
            if (SameText(k, key)) {
                size_t indent = lines[i].find_first_not_of(" \t");
                lines[i] = lines[i].substr(0, indent) + k + "=" + value;
                replaced = true;
            }
        } else if (!Trim(lines[i]).empty() && Trim(lines[i])[0] != ';' && Trim(lines[i])[0] != '#') {
            lastContent = i;
        }
    }
    if (!replaced) {
        if (foundSec) {
            lines.insert(lines.begin() + static_cast<long>(lastContent) + 1, key + "=" + value);
        } else {
            if (!lines.empty() && !Trim(lines.back()).empty()) lines.push_back("");
            lines.push_back("[" + section + "]");
            lines.push_back(key + "=" + value);
            endsWithEol = true;
        }
    }
    std::string out;
    for (size_t i = 0; i < lines.size(); ++i) {
        out += lines[i];
        if (i + 1 < lines.size() || endsWithEol) out += eol;
    }
    return out;
}

}  // namespace ini_edit
}  // namespace sr2fix
