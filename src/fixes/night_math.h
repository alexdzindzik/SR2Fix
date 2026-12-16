#pragma once
// Noites mais bonitas (item 4): logica pura, testada em unit_tests.
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace sr2fix {
namespace night {

// Relogio do jogo (exe GOG, achado pela funcao Lua set_time_of_day em 0xA45550):
//   0F B6 0D <hora>   movzx ecx, byte [hora]
//   0F B6 15 <minuto> movzx edx, byte [minuto]
//   2B F1 2B C2 85 F6 7C ?? 75 ?? 85 C0 7D ?? 83 C6 18   (diferenca para a nova hora, +24 se negativa)
// Hora (0..23) e minuto (0..59) sao bytes vizinhos; o padrao exige minuto == hora + 1.
const uint8_t kClockPattern[] = {0x0F, 0xB6, 0x0D, 0, 0, 0, 0, 0x0F, 0xB6, 0x15, 0, 0, 0, 0, 0x2B, 0xF1, 0x2B,
                                 0xC2, 0x85, 0xF6, 0x7C, 0,    0x75, 0,    0x85, 0xC0, 0x7D, 0, 0x83, 0xC6, 0x18};
const char kClockMask[] = "xxx????xxx????xxxxxxx?x?xxx?xxx";
static_assert(sizeof(kClockPattern) == sizeof(kClockMask) - 1, "padrao e mascara do relogio com tamanhos diferentes");

// Procura o padrao em buf. Devolve o endereco da hora (lido do codigo), ou 0 se nao houver exatamente uma copia
// ou se o minuto nao for o byte seguinte.
inline uint32_t FindClock(const uint8_t* buf, size_t size, int* hits) {
    const size_t n = sizeof(kClockPattern);
    uint32_t found = 0;
    int h = 0;
    for (size_t i = 0; i + n <= size; ++i) {
        bool ok = true;
        for (size_t k = 0; k < n && ok; ++k) ok = kClockMask[k] != 'x' || buf[i + k] == kClockPattern[k];
        if (!ok) continue;
        uint32_t hour, minute;
        std::memcpy(&hour, buf + i + 3, 4);
        std::memcpy(&minute, buf + i + 10, 4);
        if (minute != hour + 1) continue;
        found = hour;
        ++h;
    }
    if (hits) *hits = h;
    return h == 1 ? found : 0;
}

// Peso da gradacao noturna pela hora do jogo: 0 das 7h as 19h, sobe das 19h as 21h, 1 das 21h as 5h, desce das 5h
// as 7h (suave). Hora/minuto fora da faixa -> 0.
inline float Weight(int hour, int minute) {
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59) return 0.0f;
    float t = static_cast<float>(hour) + static_cast<float>(minute) / 60.0f;
    float w;
    if (t >= 21.0f || t < 5.0f) w = 1.0f;
    else if (t >= 19.0f) w = (t - 19.0f) / 2.0f;
    else if (t < 7.0f) w = (7.0f - t) / 2.0f;
    else w = 0.0f;
    return w * w * (3.0f - 2.0f * w);
}

// Mesmo formato de num() em tools/night_files.py: inteiro sem casas, senao ate 3 casas sem zeros no fim.
inline std::string Num(float v) {
    char b[32];
    double r = std::round(static_cast<double>(v) * 1000.0) / 1000.0;
    if (r == std::floor(r)) {
        std::snprintf(b, sizeof(b), "%d", static_cast<int>(r));
        return b;
    }
    std::snprintf(b, sizeof(b), "%.3f", r);
    std::string s = b;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

// Linha gravada em sr2fix_files\noite\_noite.txt pelo gerador.
inline std::string Stamp(float sky, float bloom, float glares, float shadow) {
    return "Sky=" + Num(sky) + ";Bloom=" + Num(bloom) + ";Glares=" + Num(glares) + ";ShadowDistance=" + Num(shadow);
}

}  // namespace night
}  // namespace sr2fix
