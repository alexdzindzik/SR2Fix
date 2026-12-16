#pragma once
// Camera a pe (logica pura, testada em unit_tests).
//
// O camera_free.xtbl do jogo vira, na memoria do exe, uma lista de "submodos" de 44 bytes:
//   lookat x,y,z | elevacao min, max (radianos) | FOV (graus) | angulo de cima (rad) | distancia | tempo de
//   transicao | flag (int) | deslocamento lateral (x_shift, o "ombro")
// Ex.: "exterior close" = 0, 1.7, 0 | -0.6545, 1.134 | 58 | 0.1562 | 4.049 | 1 | 0 | 0.
// Os submodos a pe (normal, correndo, interior) tem lookat y = 1.7 e elevacao -37.5..65 graus.
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cstdint>
#include <climits>

namespace sr2fix {
namespace camera_rules {

struct Submode {
    float lookat[3];
    float minEl, maxEl;
    float fov;
    float pitch;
    float dist;
    float blend;
    uint32_t flag;
    float xShift;
};
static_assert(sizeof(Submode) == 44, "layout do jogo");

inline bool Finite(float v) { return std::isfinite(v); }

// Parece um submodo valido?
inline bool IsSubmode(const Submode& s) {
    for (float v : {s.lookat[0], s.lookat[1], s.lookat[2], s.minEl, s.maxEl, s.fov, s.pitch, s.dist, s.blend, s.xShift})
        if (!Finite(v)) return false;
    return s.minEl > -1.6f && s.minEl < 0.0f && s.maxEl > 0.0f && s.maxEl < 1.6f && s.fov >= 20.0f &&
           s.fov <= 120.0f && s.dist > 0.3f && s.dist < 30.0f && s.pitch >= 0.0f && s.pitch < 1.5f &&
           s.lookat[1] > 0.0f && s.lookat[1] < 3.0f && std::fabs(s.lookat[0]) < 2.0f &&
           std::fabs(s.lookat[2]) < 2.0f && s.blend > 0.0f && s.blend <= 5.0f && std::fabs(s.xShift) < 3.0f &&
           s.flag <= 1;
}

// Submodo a pe comum (nao mira, nao veiculo).
inline bool IsOnFoot(const Submode& s) {
    return std::fabs(s.lookat[1] - 1.7f) < 0.01f && std::fabs(s.minEl + 0.6545f) < 0.002f &&
           std::fabs(s.maxEl - 1.134f) < 0.002f;
}

// Dos submodos a pe, os de corrida ("sprint", "interior sprint"): transicao curta (0.3 s) e override_exit_blend_time
// ligado. Os de andar ("exterior close", "interior close") tem 1 s e o flag desligado.
inline bool IsSprint(const Submode& s) { return IsOnFoot(s) && s.flag == 1 && s.blend < 0.5f; }

// Submodo "vehicle driver" (carro/moto): elevacao -35..55 graus, mira centrada. Ao entrar num veiculo o jogo grava
// nele a distancia e a altura daquele veiculo (Primary_Camera_Angle do vehicles.xtbl).
inline bool IsCar(const Submode& s) {
    return std::fabs(s.lookat[0]) < 0.01f && std::fabs(s.lookat[2]) < 0.01f && std::fabs(s.minEl + 0.6109f) < 0.002f &&
           std::fabs(s.maxEl - 0.9599f) < 0.002f;
}

inline bool ValidAt(const uint8_t* buf, size_t o) {
    Submode s;
    std::memcpy(&s, buf + o, sizeof(s));
    return IsSubmode(s);
}

// Lista de submodos (passo de 44 bytes). Algumas entradas da tabela nao passam no filtro (valores fora do
// comum), entao aceita ate 3 entradas seguidas invalidas no meio. Devolve o offset da primeira valida,
// *span = entradas do inicio ao fim (validas ou nao) e *valid = quantas validas.
inline size_t FindList(const uint8_t* buf, size_t size, size_t* span, size_t* valid) {
    const size_t rec = sizeof(Submode);
    size_t bestOff = 0, bestSpan = 0, bestValid = 0;
    for (size_t start = 0; start + rec <= size; start += 4) {
        if (!ValidAt(buf, start)) continue;
        size_t n = 0, last = 0, gap = 0, i = 0;
        for (size_t o = start; o + rec <= size && gap < 4; o += rec, ++i) {
            if (ValidAt(buf, o)) {
                ++n;
                last = i;
                gap = 0;
            } else {
                ++gap;
            }
        }
        if (n > bestValid) {
            bestValid = n;
            bestSpan = last + 1;
            bestOff = start;
        }
        start += last * rec;  // pula a lista ja medida
    }
    *span = bestSpan;
    *valid = bestValid;
    return bestOff;
}

struct Preset {
    float distScale;  // multiplica a distancia
    float fovAdd;     // soma ao FOV (graus)
    float shift;      // deslocamento lateral (+ direita, - esquerda); soma ao original
    float height;     // soma a altura do ponto de mira (lookat y)
    float pitchScale = 1.0f;  // multiplica o angulo de cima (menor = camera mais baixa, mais horizonte)
};

// Ajuste geral de FOV ([Camera] Fov), somado ao do preset.
inline Preset WithFov(Preset p, float fov) {
    p.fovAdd += fov;
    return p;
}

// Aplica o preset ao submodo original.
inline Submode Apply(const Submode& orig, const Preset& p) {
    Submode s = orig;
    s.dist = orig.dist * p.distScale;
    s.fov = orig.fov + p.fovAdd;
    if (s.fov < 20.0f) s.fov = 20.0f;
    if (s.fov > 120.0f) s.fov = 120.0f;
    s.xShift = orig.xShift + p.shift;
    s.lookat[1] = orig.lookat[1] + p.height;
    s.pitch = orig.pitch * p.pitchScale;
    return s;
}

// Igual a menos do arredondamento (o jogo refaz distancia e angulo com seno/cosseno).
inline bool SameValue(float a, float b) { return std::fabs(a - b) <= 1e-3f * (1.0f + std::fabs(b)); }

// O jogo regrava so parte do submodo do carro (mira, elevacao, angulo, distancia, ombro; nunca o FOV). Campo que
// continua com o valor que o fix escreveu nao veio do jogo: fica com o original ja conhecido, senao o ajuste seria
// somado de novo a cada entrada num carro.
inline Submode Recover(const Submode& cur, const Submode& written, const Submode& orig) {
    Submode r = cur;
    auto keep = [](float* v, float w, float o) {
        if (SameValue(*v, w)) *v = o;
    };
    for (int i = 0; i < 3; ++i) keep(&r.lookat[i], written.lookat[i], orig.lookat[i]);
    keep(&r.fov, written.fov, orig.fov);
    keep(&r.pitch, written.pitch, orig.pitch);
    keep(&r.dist, written.dist, orig.dist);
    keep(&r.xShift, written.xShift, orig.xShift);
    return r;
}

// Indice do submodo em uso: inteiro 0x24 bytes antes do bloco ativo. Visto no codigo do jogo (0x49DAB7: le o indice,
// multiplica por 44, soma o inicio da lista e copia para o registro "para") e na memoria (a pe caido = 13).
const ptrdiff_t kModeFromBlock = -0x24;

// Progresso da transicao entre submodos (float, 0 a 1), 0x18 bytes antes do bloco ativo. Visto no codigo do jogo
// (0x49A4C0, a cada quadro): abaixo de 1 ele refaz o terceiro registro do bloco misturando o primeiro (inicio da
// transicao) com o submodo da lista; ao terminar copia o submodo inteiro, poe 1 e nao mexe mais.
const ptrdiff_t kBlendFromBlock = -0x18;
inline bool BlendDone(float progress) { return progress >= 1.0f; }

// Bloco ativo da camera no jogo: [inicio da transicao][quadro anterior][em uso][posicao x,y,z ...] (registros de 44
// bytes seguidos; no codigo, "de" e "para" sao o segundo e o terceiro). Em repouso os dois ultimos sao iguais. A posicao (alvo da camera) fica logo depois de "para".
const size_t kBlockPosOffset = 3 * sizeof(Submode);

// Procura o bloco ativo: dois submodos validos e identicos seguidos, precedidos de um registro com FOV/distancia
// plausiveis, fora da lista [skipBegin, skipEnd). Devolve o offset do "atual" ou SIZE_MAX; *hits = candidatos.
inline size_t FindActiveBlock(const uint8_t* buf, size_t size, size_t skipBegin, size_t skipEnd, int* hits) {
    const size_t rec = sizeof(Submode);
    size_t found = SIZE_MAX;
    *hits = 0;
    for (size_t o = rec; o + 2 * rec + 12 <= size; o += 4) {
        if (o + 2 * rec > skipBegin && o - rec < skipEnd) continue;
        if (!ValidAt(buf, o) || std::memcmp(buf + o, buf + o + rec, rec) != 0) continue;
        Submode cur;
        std::memcpy(&cur, buf + o - rec, rec);
        if (!Finite(cur.fov) || cur.fov < 20.0f || cur.fov > 120.0f || !Finite(cur.dist) || cur.dist <= 0.0f ||
            cur.dist > 30.0f)
            continue;
        float pos[3];
        std::memcpy(pos, buf + o + 2 * rec, sizeof(pos));
        if (!Finite(pos[0]) || !Finite(pos[1]) || !Finite(pos[2]) || std::fabs(pos[0]) > 1e5f ||
            std::fabs(pos[2]) > 1e5f)
            continue;
        found = o - rec;
        ++*hits;
        o += rec;  // o par seguinte nao e outro bloco
    }
    return found;
}

// Tremida: 0 abaixo de start, cresce ate amount em full (velocidades em m/s).
inline float ShakeAmplitude(float speed, float start, float full, float amount) {
    if (!(speed > start) || amount <= 0.0f) return 0.0f;
    if (full <= start || speed >= full) return amount;
    float k = (speed - start) / (full - start);
    return amount * k * k;  // entra suave
}

// Deslocamento do ponto de mira (x lateral, y vertical) no tempo t (s): somas de senos de frequencias sem relacao
// simples, para nao parecer um vai e vem regular. |x|,|y| <= amp.
inline void ShakeOffset(double t, float amp, float* x, float* y) {
    const double tau = 6.283185307179586;
    *x = amp * static_cast<float>(0.6 * std::sin(tau * 5.3 * t) + 0.4 * std::sin(tau * 8.9 * t + 1.3));
    *y = amp * static_cast<float>(0.55 * std::sin(tau * 7.1 * t + 0.7) + 0.45 * std::sin(tau * 11.7 * t + 2.1));
}

}  // namespace camera_rules
}  // namespace sr2fix
