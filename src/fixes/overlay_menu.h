#pragma once
// Painel do overlay: lista de itens, navegacao e valores (logica pura, testada em unit_tests).
// Cada item e uma chave do sr2fix.ini; mudar o valor grava a chave e a releitura do ini aplica (ao vivo quando o
// modulo permite; senao vale ao reabrir o jogo).
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "fixes/ui_lang.h"

namespace sr2fix {
namespace overlay_menu {

enum class Kind { Bool, Choice, Range };
// Quando a mudanca vale: na hora, so ao reabrir, ou na hora so se o modulo ja estava ativo ao abrir o jogo.
enum class Live { Now, Restart, IfColor, IfFonts, IfLimiter };

struct Item {
    const char* page;     // nome da pagina (itens da mesma pagina ficam juntos)
    const char* label;    // texto na tela (Latin-1)
    const char* section;  // secao do ini
    const char* key;      // chave do ini
    Kind kind;
    const char* def;      // valor quando a chave nao esta no ini
    const char* choices;  // Choice: "valor:rotulo|valor|..." (rotulo opcional)
    float lo, hi, step;   // Range
    Live live;
    const char* group = nullptr;  // titulo do grupo que comeca neste item (Latin-1, maiusculas)
};

enum Input { kUp, kDown, kLeft, kRight, kAccept, kPrevPage, kNextPage, kClose };

struct State {
    int page = 0;
    int row = 0;
};

// Valores atuais, chave "secao.chave" em minusculas (como ParseIni devolve).
using Values = std::map<std::string, std::string>;

struct Change {
    bool changed = false;
    bool close = false;
    const Item* item = nullptr;
    std::string value;
};

inline std::string Lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

inline std::string IdOf(const Item& it) { return Lower(it.section) + "." + Lower(it.key); }

inline bool Truthy(const std::string& v) {
    std::string l = Lower(v);
    return l == "1" || l == "true" || l == "yes" || l == "on" || l == "sim";
}

// Numero com ate 2 casas, sem zeros no fim ("2", "1.5", "0.25").
inline std::string Fmt(float v) {
    char b[32];
    std::snprintf(b, sizeof(b), "%.2f", v);
    std::string s = b;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    if (s == "-0") s = "0";
    return s;
}

struct Choice {
    std::string value, label;
};

inline std::vector<Choice> Choices(const Item& it) {
    std::vector<Choice> out;
    if (!it.choices) return out;
    std::string s = it.choices;
    size_t p = 0;
    while (p <= s.size()) {
        size_t bar = s.find('|', p);
        std::string part = s.substr(p, bar == std::string::npos ? std::string::npos : bar - p);
        size_t colon = part.find(':');
        Choice c;
        c.value = colon == std::string::npos ? part : part.substr(0, colon);
        c.label = colon == std::string::npos ? part : part.substr(colon + 1);
        out.push_back(c);
        if (bar == std::string::npos) break;
        p = bar + 1;
    }
    return out;
}

inline bool SameValue(const std::string& a, const std::string& b) {
    if (Lower(a) == Lower(b)) return true;
    char* ea = nullptr;
    char* eb = nullptr;
    double x = std::strtod(a.c_str(), &ea), y = std::strtod(b.c_str(), &eb);
    return ea != a.c_str() && eb != b.c_str() && *ea == 0 && *eb == 0 && x == y;
}

inline std::string Raw(const Item& it, const Values& v) {
    auto f = v.find(IdOf(it));
    return f != v.end() ? f->second : std::string(it.def);
}

// Indice da escolha atual, ou -1 se o valor do ini nao estiver na lista.
inline int ChoiceIndex(const Item& it, const Values& v) {
    std::vector<Choice> cs = Choices(it);
    std::string r = Raw(it, v);
    for (size_t i = 0; i < cs.size(); ++i)
        if (SameValue(cs[i].value, r)) return static_cast<int>(i);
    return -1;
}

// Texto do valor na tela.
inline std::string Display(const Item& it, const Values& v) {
    std::string r = Raw(it, v);
    switch (it.kind) {
    case Kind::Bool:
        return ui_lang::T(Truthy(r) ? "LIGADO" : "DESLIGADO");
    case Kind::Choice: {
        int i = ChoiceIndex(it, v);
        return i >= 0 ? ui_lang::T(Choices(it)[static_cast<size_t>(i)].label.c_str()) : r;
    }
    case Kind::Range:
        return Fmt(static_cast<float>(std::atof(r.c_str())));
    }
    return r;
}

// Novo valor ao mover para a esquerda (-1) ou direita (+1). Bool alterna; Choice para nas pontas; Range limita.
inline std::string Step(const Item& it, const Values& v, int dir) {
    switch (it.kind) {
    case Kind::Bool:
        return Truthy(Raw(it, v)) ? "0" : "1";
    case Kind::Choice: {
        std::vector<Choice> cs = Choices(it);
        if (cs.empty()) return Raw(it, v);
        int i = ChoiceIndex(it, v);
        if (i < 0) return cs[0].value;
        int n = i + dir;
        if (n < 0) n = 0;
        if (n >= static_cast<int>(cs.size())) n = static_cast<int>(cs.size()) - 1;
        return cs[static_cast<size_t>(n)].value;
    }
    case Kind::Range: {
        float x = static_cast<float>(std::atof(Raw(it, v).c_str()));
        float k = (x - it.lo) / it.step;
        long n = static_cast<long>(k + (k >= 0 ? 0.5f : -0.5f)) + dir;  // volta para a grade do passo
        float y = it.lo + static_cast<float>(n) * it.step;
        if (y < it.lo) y = it.lo;
        if (y > it.hi) y = it.hi;
        return Fmt(y);
    }
    }
    return Raw(it, v);
}

// Paginas na ordem em que aparecem na lista.
inline std::vector<std::string> Pages(const std::vector<Item>& items) {
    std::vector<std::string> out;
    for (const Item& it : items) {
        bool seen = false;
        for (const std::string& p : out) seen = seen || p == it.page;
        if (!seen) out.push_back(it.page);
    }
    return out;
}

// Itens da pagina (indices em items).
inline std::vector<size_t> Rows(const std::vector<Item>& items, int page) {
    std::vector<std::string> pages = Pages(items);
    std::vector<size_t> out;
    if (page < 0 || page >= static_cast<int>(pages.size())) return out;
    for (size_t i = 0; i < items.size(); ++i)
        if (pages[static_cast<size_t>(page)] == items[i].page) out.push_back(i);
    return out;
}

// Aplica uma entrada. Mudanca de valor ja fica em v (a gravacao no ini e de quem chama).
inline Change Apply(State& st, const std::vector<Item>& items, Values& v, Input in) {
    Change c;
    int pages = static_cast<int>(Pages(items).size());
    if (pages == 0) {
        c.close = in == kClose;
        return c;
    }
    if (st.page < 0 || st.page >= pages) st.page = 0;
    std::vector<size_t> rows = Rows(items, st.page);
    int n = static_cast<int>(rows.size());
    if (st.row < 0 || st.row >= n) st.row = 0;
    switch (in) {
    case kUp:
        st.row = (st.row + n - 1) % n;
        break;
    case kDown:
        st.row = (st.row + 1) % n;
        break;
    case kPrevPage:
    case kNextPage:
        st.page = (st.page + (in == kNextPage ? 1 : pages - 1)) % pages;
        st.row = 0;
        break;
    case kClose:
        c.close = true;
        break;
    case kLeft:
    case kRight:
    case kAccept: {
        const Item& it = items[rows[static_cast<size_t>(st.row)]];
        int dir = in == kLeft ? -1 : 1;
        if (in == kAccept && it.kind == Kind::Range) break;  // A em numero: nada (use esquerda/direita)
        std::string nv = Step(it, v, dir);
        if (in == kAccept && it.kind == Kind::Choice) {  // A em lista: proxima, voltando ao inicio no fim
            std::vector<Choice> cs = Choices(it);
            int i = ChoiceIndex(it, v);
            if (!cs.empty()) nv = cs[static_cast<size_t>((i + 1) % static_cast<int>(cs.size()))].value;
        }
        if (!SameValue(nv, Raw(it, v)) || it.kind == Kind::Bool) {
            v[IdOf(it)] = nv;
            c.changed = true;
            c.item = &it;
            c.value = nv;
        }
        break;
    }
    }
    return c;
}

}  // namespace overlay_menu
}  // namespace sr2fix
