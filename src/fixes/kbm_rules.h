#pragma once
// Atividade de teclado/mouse a partir do que o DirectInput entrega ao jogo (logica pura, testada em unit_tests).
// So conta o que e claramente intencional: uma tecla ou botao que passou de solto para apertado, ou o mouse
// andando de verdade (soma do movimento numa janela curta). Tecla "presa" no estado e ruido do sensor do mouse
// nao contam: com elas os prompts voltavam para o teclado sozinhos.
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace sr2fix {
namespace kbm_rules {

const int kMouseTravel = 40;          // contagens somadas para valer como "mexeu o mouse"
const uint32_t kMouseWindowMs = 400;  // janela da soma

// Estado imediato do teclado (256 bytes): devolve a primeira tecla que estava solta em prev e agora esta
// apertada (-1 = nenhuma). prev e atualizado.
inline int KeyPressed(uint8_t* prev, const uint8_t* cur, size_t size) {
    int hit = -1;
    for (size_t i = 0; i < size; ++i) {
        bool now = (cur[i] & 0x80) != 0, was = (prev[i] & 0x80) != 0;
        if (now && !was && hit < 0) hit = static_cast<int>(i);
        prev[i] = cur[i];
    }
    return hit;
}

struct MouseTravel {
    uint32_t start = 0;
    int sum = 0;
    uint8_t buttons[8] = {};
};

// Soma movimento; true quando passa de kMouseTravel dentro da janela.
inline bool AddMove(MouseTravel& m, int dx, int dy, uint32_t now) {
    if (!dx && !dy) return false;
    if (m.sum == 0 || now - m.start > kMouseWindowMs) {
        m.start = now;
        m.sum = 0;
    }
    m.sum += std::abs(dx) + std::abs(dy);
    if (m.sum >= kMouseTravel) {
        m.sum = 0;
        return true;
    }
    return false;
}

// DIMOUSESTATE (16 bytes) ou DIMOUSESTATE2 (20): lX, lY, lZ e botoes. Devolve o motivo ou nullptr.
inline const char* MouseState(MouseTravel& m, const uint8_t* state, size_t size, uint32_t now) {
    if (size < 12) return nullptr;
    int32_t v[3];
    std::memcpy(v, state, sizeof(v));
    const char* why = nullptr;
    for (size_t i = 12; i < size && i < 20; ++i) {
        bool down = (state[i] & 0x80) != 0, was = (m.buttons[i - 12] & 0x80) != 0;
        if (down && !was) why = "botao do mouse";
        m.buttons[i - 12] = state[i];
    }
    if (!why && v[2] != 0) why = "roda do mouse";
    if (AddMove(m, v[0], v[1], now) && !why) why = "mouse andou";
    return why;
}

// Um evento bufferizado (DIDEVICEOBJECTDATA: dwOfs, dwData).
inline bool KeyboardEvent(uint32_t, uint32_t data) { return (data & 0x80) != 0; }  // tecla apertada
inline const char* MouseEvent(MouseTravel& m, uint32_t ofs, uint32_t data, uint32_t now) {
    int32_t d = static_cast<int32_t>(data);
    if (ofs == 0) return AddMove(m, d, 0, now) ? "mouse andou" : nullptr;
    if (ofs == 4) return AddMove(m, 0, d, now) ? "mouse andou" : nullptr;
    if (ofs == 8) return data ? "roda do mouse" : nullptr;
    return (data & 0x80) ? "botao do mouse" : nullptr;
}

}  // namespace kbm_rules
}  // namespace sr2fix
