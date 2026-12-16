#pragma once
// Botoes do controle nos prompts (logica pura, testada em unit_tests).
//
// O jogo monta a imagem de tecla dos prompts numa funcao cdecl  wchar_t* f(int* binds, int count)  que, para
// cada comando (bind), le a tecla em tabela[bind] = {tecla (scancode DirectInput), botao do pad} e escreve
// "[format][scale:0.7][image:ui_ctrl_PC_key_%s][/format]". Os icones do Xbox 360 (ui_ctrl_360_*) existem nos
// arquivos do jogo. Tudo e achado por padrao de bytes a partir do texto dessa marcacao.
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace sr2fix {
namespace prompt_rules {

// Numeracao de botoes do pad no jogo (controle de Xbox via DirectInput): 0 A, 1 B, 2 X, 3 Y, 4 LB, 5 RB,
// 6 Back, 7 Start, 8 LS, 9 RS, 10 LT, 11 RT; 16..19 direcional (direita, cima, esquerda, baixo).
inline const char* PadImage(int pad) {
    static const char* const kButtons[] = {
        "ui_ctrl_360_btn_a",  "ui_ctrl_360_btn_b",    "ui_ctrl_360_btn_x",     "ui_ctrl_360_btn_y",
        "ui_ctrl_360_btn_lb", "ui_ctrl_360_btn_rb",   "ui_ctrl_360_btn_back",  "ui_ctrl_360_btn_start",
        "ui_ctrl_360_btn_ls", "ui_ctrl_360_btn_rs",   "ui_ctrl_360_btn_lt",    "ui_ctrl_360_btn_rt"};
    static const char* const kDpad[] = {"ui_ctrl_360_dpad_r", "ui_ctrl_360_dpad_u", "ui_ctrl_360_dpad_l",
                                        "ui_ctrl_360_dpad_d"};
    if (pad >= 0 && pad < 12) return kButtons[pad];
    if (pad >= 16 && pad < 20) return kDpad[pad - 16];
    return nullptr;
}

// Escolhe a imagem para um grupo de comandos (ex.: W A S D juntos). Um so comando: o botao dele.
// Varios: se todos forem direcional, o direcional inteiro; senao o primeiro que tiver botao.
inline const char* GroupImage(const int* pads, int count) {
    if (count <= 0) return nullptr;
    if (count == 1) return PadImage(pads[0]);
    bool allDpad = true;
    const char* first = nullptr;
    for (int i = 0; i < count; ++i) {
        if (!(pads[i] >= 16 && pads[i] < 20)) allDpad = false;
        if (!first) first = PadImage(pads[i]);
    }
    if (allDpad) return "ui_ctrl_360_dpad_n";
    return first;
}

// Nome curto do botao (ini) -> numero do jogo. -1 se nao conhecer.
inline int PadFromName(const char* n, size_t len) {
    static const char* const kNames[] = {"a", "b", "x", "y", "lb", "rb", "back", "start", "ls", "rs", "lt", "rt",
                                         nullptr, nullptr, nullptr, nullptr, "dr", "du", "dl", "dd"};
    for (int i = 0; i < 20; ++i) {
        if (!kNames[i] || std::strlen(kNames[i]) != len) continue;
        bool eq = true;
        for (size_t k = 0; k < len; ++k) {
            char c = n[k];
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
            if (c != kNames[i][k]) eq = false;
        }
        if (eq) return i;
    }
    return -1;
}

// "14:B, 19:Y" -> over[comando] = botao (over com n posicoes, -1 = sem troca). Devolve quantas trocas leu,
// ou -1 se o texto estiver mal formado.
inline int ParseOverrides(const char* s, int* over, int n) {
    for (int i = 0; i < n; ++i) over[i] = -1;
    int read = 0;
    const char* p = s;
    while (*p) {
        while (*p == ' ' || *p == ',' || *p == ';') ++p;
        if (!*p) break;
        int cmd = 0, digits = 0;
        while (*p >= '0' && *p <= '9') cmd = cmd * 10 + (*p++ - '0'), ++digits;
        if (!digits || *p++ != ':') return -1;
        const char* name = p;
        while (*p && *p != ',' && *p != ';' && *p != ' ') ++p;
        int pad = PadFromName(name, static_cast<size_t>(p - name));
        if (pad < 0 || cmd >= n) return -1;
        over[cmd] = pad;
        ++read;
    }
    return read;
}

// Botao do pad para um comando. Alguns comandos so existem no teclado (botao -1 na tabela), mas a mesma tecla
// tem botao em outro comando (ex.: R e "usar/pegar" a pe, -1, e tambem o comando com o botao A). Nesse caso usa o
// botao do outro comando com a mesma tecla. *sibling recebe o comando usado (ou bind). -1 = nenhum botao.
inline int PadFor(const int32_t* table, uint32_t count, int bind, int* sibling) {
    *sibling = bind;
    if (bind < 0 || static_cast<uint32_t>(bind) >= count) return -1;
    int pad = table[bind * 2 + 1];
    if (PadImage(pad)) return pad;
    int key = table[bind * 2];
    if (key < 0) return -1;
    for (uint32_t j = 0; j < count; ++j)
        if (table[j * 2] == key && PadImage(table[j * 2 + 1])) {
            *sibling = static_cast<int>(j);
            return table[j * 2 + 1];
        }
    return -1;
}

// Codigo da funcao: "cmp eax, N / jae +7 / mov edi, [eax*8 + TABELA]" -> TABELA e N (quantidade de comandos).
inline bool FindBindTable(const uint8_t* code, size_t size, uint32_t* table, uint32_t* count) {
    for (size_t i = 0; i + 12 <= size; ++i) {
        const uint8_t* p = code + i;
        if (p[0] == 0x83 && p[1] == 0xF8 && p[3] == 0x73 && p[4] == 0x07 && p[5] == 0x8B && p[6] == 0x3C &&
            p[7] == 0xC5) {
            std::memcpy(table, p + 8, 4);
            *count = p[2];
            return *count > 0;
        }
    }
    return false;
}

// Inicio de funcao: volta ate o preenchimento de int3 (0xCC 0xCC) antes de pos. 0 se nao achar em maxBack.
inline size_t FuncStart(const uint8_t* code, size_t pos, size_t maxBack) {
    for (size_t back = 0; back < maxBack && pos >= back + 2; ++back) {
        size_t o = pos - back;
        if (code[o - 1] == 0xCC && code[o - 2] == 0xCC) return o;
    }
    return 0;
}

// Modo automatico: controle ou teclado. O Windows (ou o Steam/driver do controle) registra uma entrada de
// teclado/mouse logo depois de cada uso do controle (visto no log: ~0,1-0,3 s depois). Por isso so volta para o
// teclado quando houver teclado/mouse pelo menos graceMs depois do ultimo uso do controle. Tempos do GetTickCount.
// Icones de tecla que os menus (scripts do jogo, ramo "PC") pedem por nome -> icone do controle 360 equivalente,
// o mesmo que o script usa no Xbox. Nomes comparados sem diferenciar maiusculas. nullptr = deixar como esta.
// A e X ficam de fora: os menus do PC ja pedem "ui_ctrl_360_btn_a"/"_x" (que no PC original eram o desenho do Enter;
// com tools/button_icons.py viram o A e o X do controle).
inline bool SameName(const char* a, const char* lowerB) {
    while (*a && *lowerB) {
        char c = *a;
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (c != *lowerB) return false;
        ++a, ++lowerB;
    }
    return !*a && !*lowerB;
}
inline const char* MenuPadImage(const char* name) {
    static const char* const kMap[][2] = {
        {"ui_ctrl_pc_key_esc", "ui_ctrl_360_btn_b"},    {"ui_ctrl_pc_key_e", "ui_ctrl_360_btn_y"},
        {"ui_ctrl_pc_mouse", "ui_ctrl_360_btn_rs"},     {"ui_ctrl_pc_key_ctrl", "ui_ctrl_360_btn_lt"},
        {"ui_ctrl_pc_key_shift", "ui_ctrl_360_btn_rt"}, {"ui_ctrl_pc_dpad_lr", "ui_ctrl_360_dpad_lr"},
        {"ui_ctrl_pc_key_tab", "ui_ctrl_360_btn_back"},
    };
    if (!name) return nullptr;
    for (const auto& m : kMap)
        if (SameName(name, m[0])) return m[1];
    return nullptr;
}

// Com teclado/mouse em uso: os menus do PC pedem "ui_ctrl_360_btn_a"/"_x" para a tecla Enter (no PC original os dois
// nomes apontavam para o desenho do Enter). Com os icones A/X corrigidos (tools/button_icons.py) isso mostraria o A do
// controle para quem usa teclado, entao volta para o desenho da tecla Enter. nullptr = deixar como esta.
inline const char* MenuKeyboardImage(const char* name) {
    if (!name) return nullptr;
    if (SameName(name, "ui_ctrl_360_btn_a") || SameName(name, "ui_ctrl_360_btn_x")) return "ui_ctrl_PC_key_enter";
    return nullptr;
}

inline bool PadWins(uint32_t lastPad, uint32_t lastKbm, uint32_t graceMs) {
    if (!lastPad) return false;
    return static_cast<int32_t>(lastKbm - lastPad) < static_cast<int32_t>(graceMs);
}

}  // namespace prompt_rules
}  // namespace sr2fix
