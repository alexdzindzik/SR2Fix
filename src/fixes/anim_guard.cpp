#include "fixes/anim_guard.h"

#include <windows.h>

#include <cstdint>
#include <cstring>

#include "core/log.h"
#include "core/patch.h"
#include "fixes/mem_track_rules.h"

// Os 2 pontos (enderecos do exe GOG; no da Steam saem da mesma assinatura depois de decifrado):
//
// 1a passada, 0xCE9F8x (referencia, nao muda):
//     fcom dword [ebp+10h]; fnstsw ax; test ah,05h; jp pula      -> entra so se 0 < peso; NaN pula
// 2a passada, 0xCEA2A6 (animacoes normais):
//     fxch; fcom dword [edx+14h]; fnstsw ax; test ah,01h; jz 0xCEA5BF   -> NaN liga C0 e entra
// 3a passada, 0xCEA647 (animacoes aditivas, flag 0x2000):
//     fxch; fcom dword [eax];     fnstsw ax; test ah,01h; jz 0xCEA8DD   -> idem
// Peso por osso, 0xCEA123 (achado no crash de 16/12/2026 ao entrar no carro, sr2_pc.exe+0x8E3FE2):
//     fcom dword [edi]; fnstsw ax; test ah,01h (F6 C4 01); jne 0xCEA12C (75 04)
//     C0=1 -> chama 0xCE3F90, que le a tabela de ossos da camada; NaN liga C0 e chama com a camada nao preparada
//     (tabela nula). Senao cai em 0xCEA128 "fst [ebx]" = grava peso 0 para o osso. Roda antes da 2a passada.
//     Os 5 bytes "test ah,01h; jne +4" viram "jmp stubC"; o numero da animacao esta em [edi-20h].
//
// Em cada um dos 2 pontos os 9 bytes "test ah,01h; jz rel32" viram "jmp stub; nop x4". O stub faz o teste da 1a
// passada (test ah,05h; jp): peso > 0 continua (C0=1, C2=0), peso <= 0 pula como antes, NaN (C0=C2=C3=1) agora pula.
// Quando pula por NaN (C2=1) conta e guarda o numero da animacao (indice na tabela 0x024F2F00): na 2a passada esta
// em [edx-0Ch] (o jogo le "mov eax,[edx-0Ch]" logo depois); na 3a, em [[esp+14h]-20h] (o jogo le
// "mov ecx,[esp+14h]; mov eax,[ecx-20h]"). Flags e registradores voltam como estavam (pushfd/popfd).

namespace sr2fix {
namespace anim_guard {
namespace {

bool g_enabled = true;
bool g_ready = false;

// Destinos lidos dos proprios jz originais (continua = depois do jz; pula = alvo do jz).
uintptr_t g_contA = 0, g_skipA = 0, g_contB = 0, g_skipB = 0, g_contC = 0, g_skipC = 0;
volatile LONG g_hitsA = 0, g_hitsB = 0, g_hitsC = 0;  // NaN pegos (2a, 3a passadas e peso por osso), desde o inicio
bool g_siteC = false;
volatile LONG g_lastAnim = -1;

LONG g_loggedA = 0, g_loggedB = 0, g_loggedC = 0;
uint32_t g_frames = 0;
int64_t g_freq = 0, g_secStart = 0, g_lastLog = 0;
double g_fps = 0;

// 2a passada. test ah,5 + jp pula com peso <= 0 ou NaN; test ah,4 (C2) separa o NaN, o unico que conta.
__declspec(naked) void StubA() {
    __asm {
        test ah, 05h
        jp skipA
        jmp dword ptr [g_contA]
    skipA:
        test ah, 04h
        jz goA
        pushfd
        push eax
        mov eax, [edx - 0Ch]
        mov g_lastAnim, eax
        lock inc g_hitsA
        pop eax
        popfd
    goA:
        jmp dword ptr [g_skipA]
    }
}

// 3a passada: igual ao StubA. O +8 em [esp+8+14h] desconta o pushfd e o push ecx feitos aqui.
__declspec(naked) void StubB() {
    __asm {
        test ah, 05h
        jp skipB
        jmp dword ptr [g_contB]
    skipB:
        test ah, 04h
        jz goB
        pushfd
        push ecx
        mov ecx, [esp + 8 + 14h]
        mov ecx, [ecx - 20h]
        mov g_lastAnim, ecx
        lock inc g_hitsB
        pop ecx
        popfd
    goB:
        jmp dword ptr [g_skipB]
    }
}

// Peso por osso: mesmo teste, com a animacao em [edi-20h].
__declspec(naked) void StubC() {
    __asm {
        test ah, 05h
        jp skipC
        jmp dword ptr [g_contC]
    skipC:
        test ah, 04h
        jz goC
        pushfd
        push eax
        mov eax, [edi - 20h]
        mov g_lastAnim, eax
        lock inc g_hitsC
        pop eax
        popfd
    goC:
        jmp dword ptr [g_skipC]
    }
}

int64_t Now() {
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return c.QuadPart;
}

// Acha o ponto, confere os 9 bytes e instala "jmp stub; nop x4". Devolve false sem alterar nada se algo nao bate.
bool Install(const char* name, const char* aob, size_t off, void* stub, uintptr_t* cont, uintptr_t* skip) {
    uint8_t pat[64];
    char mask[65];
    size_t n = mem_track_rules::ParseAob(aob, pat, mask, sizeof(pat));
    int hits = 0;
    uintptr_t at = n ? patch::FindUnique("AnimNaNGuard", name, pat, mask, n, &hits) : 0;
    if (!at) {
        LOG_W("[AnimNaNGuard] %s: assinatura encontrada %d vezes (esperado 1); protecao nao instalada", name, hits);
        return false;
    }
    uintptr_t site = at + off;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(site);
    if (!(p[0] == 0xF6 && p[1] == 0xC4 && p[2] == 0x01 && p[3] == 0x0F && p[4] == 0x84)) {
        LOG_W("[AnimNaNGuard] %s: bytes inesperados em 0x%08X; protecao nao instalada", name, static_cast<unsigned>(site));
        return false;
    }
    int32_t rel;
    std::memcpy(&rel, p + 5, 4);
    *cont = site + 9;
    *skip = site + 9 + rel;
    uint8_t code[9] = {0xE9, 0, 0, 0, 0, 0x90, 0x90, 0x90, 0x90};
    int32_t jmp = static_cast<int32_t>(reinterpret_cast<uintptr_t>(stub) - (site + 5));
    std::memcpy(code + 1, &jmp, 4);
    if (!patch::Write("AnimNaNGuard", name, site, code, sizeof(code))) return false;
    LOG_I("[AnimNaNGuard] %s em 0x%08X: \"test ah,01h; jz 0x%08X\" -> jmp para o teste da 1a passada (NaN pula)", name,
          static_cast<unsigned>(site), static_cast<unsigned>(*skip));
    return true;
}

// Ponto do peso por osso: "test ah,01h; jne rel8" (5 bytes) -> "jmp stubC".
bool InstallShort(const char* name, const char* aob, size_t off) {
    uint8_t pat[64];
    char mask[65];
    size_t n = mem_track_rules::ParseAob(aob, pat, mask, sizeof(pat));
    int hits = 0;
    uintptr_t at = n ? patch::FindUnique("AnimNaNGuard", name, pat, mask, n, &hits) : 0;
    if (!at) {
        LOG_W("[AnimNaNGuard] %s: assinatura encontrada %d vezes (esperado 1); este ponto fica sem protecao", name, hits);
        return false;
    }
    uintptr_t site = at + off;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(site);
    if (!(p[0] == 0xF6 && p[1] == 0xC4 && p[2] == 0x01 && p[3] == 0x75)) {
        LOG_W("[AnimNaNGuard] %s: bytes inesperados em 0x%08X; este ponto fica sem protecao", name, static_cast<unsigned>(site));
        return false;
    }
    g_skipC = site + 5;                                    // cai no "fst [ebx]" = peso 0 para o osso
    g_contC = site + 5 + static_cast<int8_t>(p[4]);        // alvo do jne = chama a leitura dos ossos
    uint8_t code[5] = {0xE9, 0, 0, 0, 0};
    int32_t jmp = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&StubC) - (site + 5));
    std::memcpy(code + 1, &jmp, 4);
    if (!patch::Write("AnimNaNGuard", name, site, code, sizeof(code))) return false;
    LOG_I("[AnimNaNGuard] %s em 0x%08X: \"test ah,01h; jne 0x%08X\" -> jmp para o teste da 1a passada (NaN pula)", name,
          static_cast<unsigned>(site), static_cast<unsigned>(g_contC));
    return true;
}

// Alvos falsos do StubC no teste automatico: 1 = usaria o osso, 0 = pularia.
__declspec(naked) int RetUse() {
    __asm {
        mov eax, 1
        ret
    }
}
__declspec(naked) int RetSkip() {
    __asm {
        xor eax, eax
        ret
    }
}

}  // namespace

int SelfTestPerBone(float weight, long* anim) {
    if (g_ready) return -1;  // nunca com o patch ativo no jogo
    uintptr_t saveCont = g_contC, saveSkip = g_skipC;
    LONG saveLast = g_lastAnim;
    g_contC = reinterpret_cast<uintptr_t>(&RetUse);
    g_skipC = reinterpret_cast<uintptr_t>(&RetSkip);
    uint32_t block[16] = {};
    block[0] = 0x83;  // numero da animacao em [edi-20h]
    std::memcpy(&block[8], &weight, 4);
    uint32_t* w = &block[8];
    int r = -1;
    g_lastAnim = -1;
    __asm {
        push edi
        mov edi, w
        fldz
        fcom dword ptr [edi]
        fnstsw ax
        fstp st(0)
        call StubC
        mov r, eax
        pop edi
    }
    if (anim) *anim = g_lastAnim;
    g_lastAnim = saveLast;
    g_contC = saveCont;
    g_skipC = saveSkip;
    return r;
}

long PerBoneHits() { return g_hitsC; }

void Configure(bool enabled) { g_enabled = enabled; }
bool Enabled() { return g_enabled; }

void Start() {
    if (!g_enabled || g_ready) return;
    bool a = Install("mistura 2a passada",
                     "8B 42 FC 89 44 24 24 0F 85 ?? ?? ?? ?? D9 C9 D8 52 14 DF E0 F6 C4 01 0F 84 ?? ?? ?? ?? 8B 42 F4", 20,
                     reinterpret_cast<void*>(&StubA), &g_contA, &g_skipA);
    bool b = Install("mistura 3a passada",
                     "F7 40 EC 00 20 00 00 8B 50 E8 89 54 24 3C 0F 84 ?? ?? ?? ?? 8B 44 24 14 D9 C9 D8 10 DF E0 F6 C4 01 "
                     "0F 84 ?? ?? ?? ?? 8B 4C 24 14 8B 41 E0",
                     30, reinterpret_cast<void*>(&StubB), &g_contB, &g_skipB);
    // Peso por osso: independente dos outros 2 (o teste novo e o mesmo da 1a passada, entao nao desalinha nada).
    g_siteC = InstallShort("peso por osso", "8D BC 02 78 02 00 00 D8 17 DF E0 F6 C4 01 75 04 D9 13 EB ?? 8B 4F E8", 11);
    if (a != b) {
        // So metade instalada: desfaz para nao deixar a funcao com os dois testes diferentes.
        if (a) patch::Restore("AnimNaNGuard", "mistura 2a passada");
        if (b) patch::Restore("AnimNaNGuard", "mistura 3a passada");
        LOG_W("[AnimNaNGuard] so um dos 2 pontos foi achado; patch desfeito");
        return;
    }
    if (!a && !g_siteC) return;
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    g_freq = f.QuadPart;
    g_secStart = g_lastLog = Now();
    g_ready = true;
    LOG_I("[AnimNaNGuard] ativo: peso de animacao NaN e ignorado em %d de 3 pontos da mistura (passadas 2 e 3: %s; peso "
          "por osso: %s)",
          (a ? 2 : 0) + (g_siteC ? 1 : 0), a ? "sim" : "nao", g_siteC ? "sim" : "nao");
}

void OnPresent() {
    if (!g_ready) return;
    ++g_frames;
    int64_t now = Now();
    if (now - g_secStart >= g_freq) {
        g_fps = g_frames * static_cast<double>(g_freq) / static_cast<double>(now - g_secStart);
        g_frames = 0;
        g_secStart = now;
    }
    LONG a = g_hitsA, b = g_hitsB, c = g_hitsC;
    if ((a != g_loggedA || b != g_loggedB || c != g_loggedC) && now - g_lastLog >= 5 * g_freq) {
        LOG_W("[AnimNaNGuard] peso NaN ignorado: +%ld no peso por osso, +%ld na mistura normal, +%ld na aditiva (total "
              "%ld/%ld/%ld); ultima animacao %ld; %.0f fps",
              c - g_loggedC, a - g_loggedA, b - g_loggedB, c, a, b, static_cast<long>(g_lastAnim), g_fps);
        g_loggedA = a;
        g_loggedB = b;
        g_loggedC = c;
        g_lastLog = now;
    }
}

}  // namespace anim_guard
}  // namespace sr2fix
