#pragma once
// Atalhos no controle (logica pura, testada em unit_tests): segurar Back e apertar o D-pad.
// Enquanto Back esta segurado o jogo nao ve Back nem o D-pad; se Back for solto sem atalho, o jogo recebe um toque
// de Back logo depois (para o mapa/menu continuar funcionando).
#include <cstdint>

namespace sr2fix {
namespace pad_rules {

const uint16_t kUp = 0x0001, kDown = 0x0002, kLeft = 0x0004, kRight = 0x0008, kDpad = 0x000F, kBack = 0x0020;
const uint32_t kBackPulseMs = 150;

struct ComboState {
    bool backHeld = false;
    bool used = false;       // algum atalho foi usado neste aperto de Back
    bool pulse = false;      // devolvendo um toque de Back ao jogo
    uint32_t pulseEnd = 0;
    uint16_t prevDpad = 0;
    uint16_t suppressed = 0;  // direcoes usadas no atalho e ainda seguradas: o jogo so ve depois de soltar
};

// Recebe os botoes lidos do controle; devolve os botoes que o jogo deve ver e, em *fired, as direcoes do D-pad
// apertadas agora com Back segurado.
inline uint16_t Process(ComboState& st, uint16_t buttons, uint32_t now, uint16_t* fired) {
    uint16_t dpad = buttons & kDpad;
    uint16_t out = buttons;
    *fired = 0;
    if (buttons & kBack) {
        if (!st.backHeld) {
            st.backHeld = true;
            st.used = false;
            st.pulse = false;
        }
        *fired = dpad & static_cast<uint16_t>(~st.prevDpad);
        if (*fired) st.used = true;
        st.suppressed |= dpad;
        out = buttons & static_cast<uint16_t>(~(kBack | kDpad));
    } else {
        if (st.backHeld) {
            st.backHeld = false;
            if (!st.used) {
                st.pulse = true;
                st.pulseEnd = now + kBackPulseMs;
            }
        }
        st.suppressed &= dpad;
        out = buttons & static_cast<uint16_t>(~st.suppressed);
        if (st.pulse) {
            if (static_cast<int32_t>(st.pulseEnd - now) > 0) out |= kBack;
            else st.pulse = false;
        }
    }
    st.prevDpad = dpad;
    return out;
}

}  // namespace pad_rules
}  // namespace sr2fix
