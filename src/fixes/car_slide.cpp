#include "fixes/car_slide.h"

#include <windows.h>

#include <cstring>

#include "core/log.h"
#include "core/patch.h"

namespace sr2fix {
namespace car_slide {
namespace {

volatile LONG g_off = 0;

// No lugar do cmp do jogo: ZF=1 ("nao esta derrapando") com a opcao desligada; senao, a mesma comparacao. So mexe nas flags.
__declspec(naked) void SlideTest() {
    __asm {
        cmp g_off, 0
        jne skip
        cmp byte ptr [eax + 174h], 0
        ret
    skip:
        cmp esp, esp
        ret
    }
}

}  // namespace

void SetEnabled(bool gameSwing) { InterlockedExchange(&g_off, gameSwing ? 0 : 1); }

void Start() {
    uintptr_t at = patch::FindUnique("Camera", "giro no freio de mao", kPattern, kMask, sizeof(kPattern));
    if (!at) {
        LOG_W("[Camera] Giro da camera no freio de mao nao encontrado; CarSlideCamera sem efeito");
        return;
    }
    uint8_t code[kCmpLen] = {0xE8, 0, 0, 0, 0, 0x90, 0x90};  // call SlideTest / nop / nop
    int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&SlideTest) - (at + 5));
    std::memcpy(code + 1, &rel, sizeof(rel));
    if (patch::Write("Camera", "Giro no freio de mao", at, code, sizeof(code)))
        LOG_I("[Camera] Giro da camera no freio de mao: %s", g_off ? "desligado" : "original do jogo");
}

}  // namespace car_slide
}  // namespace sr2fix
