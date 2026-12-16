#include "fixes/camera_fix.h"

#include <windows.h>

#include <cmath>
#include <cstring>
#include <vector>

#include "core/log.h"
#include "fixes/overlay.h"
#include "fixes/ui_lang.h"
#include "fixes/camera_rules.h"
#include "fixes/car_recenter.h"
#include "fixes/car_slide.h"
#include "fixes/pad_shortcuts.h"

namespace sr2fix {
namespace camera_fix {
namespace {

using camera_rules::Preset;
using camera_rules::Submode;

Settings g_s;
const char* const kNames[] = {"original", "longe", "ombro direito", "ombro esquerdo"};
const int kPresets = 4;

struct Slot {
    Submode* p;
    bool car;
    Submode orig;
    Submode written;
};
std::vector<Slot> g_slots;

uintptr_t g_listBegin = 0, g_listEnd = 0;

// Tremida: bloco ativo da camera ([atual][de][para][posicao]) e estado por quadro. Tudo que escreve nas copias
// ativas (presets e tremida) passa por g_lock.
CRITICAL_SECTION g_lock;
uint8_t* volatile g_block = nullptr;
Submode g_shakeBase[2], g_shakeLast[2];
bool g_shakeHave = false, g_shakeOn = false;
float g_pos[3];
LARGE_INTEGER g_lastT = {}, g_freq = {};
float g_speed = 0.0f;  // m/s, suavizada
double g_shakeT = 0.0;

int g_preset = 0;    // a pe
int g_carStyle = 0;  // carro: 0 original, 1 GTA 4

Preset CarPreset(int style) {
    if (!style) return {1.0f, 0.0f, 0.0f, 0.0f};
    return {g_s.carDistance, g_s.carFov, 0.0f, g_s.carHeight, g_s.carPitch};
}

Preset PresetFor(int i) {
    switch (i) {
        case 1: return {g_s.farDistance, g_s.farFov, 0.0f, 0.0f};
        case 2: return {g_s.shoulderDistance, 0.0f, g_s.shoulderOffset, g_s.shoulderHeight};
        case 3: return {g_s.shoulderDistance, 0.0f, -g_s.shoulderOffset, g_s.shoulderHeight};
        default: return {1.0f, 0.0f, 0.0f, 0.0f};
    }
}

bool Writable(DWORD prot) {
    if (prot & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    return (prot & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

bool Locate() {
    HMODULE exe = GetModuleHandleW(nullptr);
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exe);
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const uint8_t*>(exe) + dos->e_lfanew);
    uintptr_t start = reinterpret_cast<uintptr_t>(exe), end = start + nt->OptionalHeader.SizeOfImage;
    uint8_t* bestPtr = nullptr;
    size_t best = 0, bestSpan = 0;
    int lists = 0;
    MEMORY_BASIC_INFORMATION mbi;
    for (uintptr_t p = start; p < end && VirtualQuery(reinterpret_cast<void*>(p), &mbi, sizeof(mbi));
         p = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize) {
        if (mbi.State != MEM_COMMIT || !Writable(mbi.Protect)) continue;
        uint8_t* b = static_cast<uint8_t*>(mbi.BaseAddress);
        size_t size = mbi.RegionSize;
        if (reinterpret_cast<uintptr_t>(b) + size > end) size = end - reinterpret_cast<uintptr_t>(b);
        size_t span = 0, n = 0;
        size_t off = camera_rules::FindList(b, size, &span, &n);
        if (n >= 8) ++lists;
        if (n > best) {
            best = n;
            bestSpan = span;
            bestPtr = b + off;
        }
    }
    if (best < 8) return false;
    if (lists > 1) LOG_W("[Camera] %d listas parecidas na memoria; usando a maior (%zu submodos)", lists, best);
    g_slots.clear();
    for (size_t i = 0; i < bestSpan; ++i) {
        Submode* s = reinterpret_cast<Submode*>(bestPtr + i * sizeof(Submode));
        if (!camera_rules::IsSubmode(*s)) continue;
        if (camera_rules::IsOnFoot(*s)) g_slots.push_back({s, false, *s, *s});
        else if (camera_rules::IsCar(*s)) g_slots.push_back({s, true, *s, *s});
    }
    size_t foot = 0;
    for (const Slot& s : g_slots) foot += s.car ? 0 : 1;
    if (foot < 2) {
        static bool warned = false;
        if (warned) {
            g_slots.clear();
            return false;
        }
        warned = true;
        LOG_W("[Camera] Lista de %zu submodos em 0x%p, mas so %zu a pe; nada alterado", best, bestPtr, foot);
        g_slots.clear();
        return false;
    }
    g_listBegin = reinterpret_cast<uintptr_t>(bestPtr);
    g_listEnd = g_listBegin + bestSpan * sizeof(Submode);
    LOG_I("[Camera] Lista de %zu submodos (%zu validos) em 0x%p; %zu a pe, %zu de carro:", bestSpan, best, bestPtr, foot,
          g_slots.size() - foot);
    for (const Slot& s : g_slots)
        LOG_I("[Camera]   0x%p (%s): FOV %.0f, distancia %.2f, ombro %.2f", s.p, s.car ? "carro" : "a pe", s.orig.fov,
              s.orig.dist, s.orig.xShift);
    return true;
}

bool IsSlot(const uint8_t* p) {
    for (const Slot& s : g_slots)
        if (reinterpret_cast<const uint8_t*>(s.p) == p) return true;
    return false;
}

// O jogo copia o submodo ativo (camera atual / destino da transicao) para outra area e so rele a lista quando
// troca de submodo. Para o preset valer na hora, troca tambem as copias identicas aos valores anteriores.
int ReplaceCopies(const std::vector<Submode>& before) {
    HMODULE exe = GetModuleHandleW(nullptr);
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exe);
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const uint8_t*>(exe) + dos->e_lfanew);
    uintptr_t start = reinterpret_cast<uintptr_t>(exe), end = start + nt->OptionalHeader.SizeOfImage;
    int copies = 0;
    MEMORY_BASIC_INFORMATION mbi;
    for (uintptr_t p = start; p < end && VirtualQuery(reinterpret_cast<void*>(p), &mbi, sizeof(mbi));
         p = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize) {
        if (mbi.State != MEM_COMMIT || !Writable(mbi.Protect)) continue;
        uint8_t* b = static_cast<uint8_t*>(mbi.BaseAddress);
        size_t size = mbi.RegionSize;
        if (reinterpret_cast<uintptr_t>(b) + size > end) size = end - reinterpret_cast<uintptr_t>(b);
        for (size_t o = 0; o + sizeof(Submode) <= size; o += 4) {
            for (size_t k = 0; k < g_slots.size(); ++k) {
                if (std::memcmp(b + o, &before[k], sizeof(Submode)) != 0 || IsSlot(b + o)) continue;
                std::memcpy(b + o, &g_slots[k].written, sizeof(Submode));
                ++copies;
                break;
            }
        }
    }
    return copies;
}

Preset SlotPreset(const Slot& s) {
    int foot = g_preset;
    if (foot >= 2 && g_s.shoulderSprintReturn && camera_rules::IsSprint(s.orig)) foot = 0;
    return camera_rules::WithFov(s.car ? CarPreset(g_carStyle) : PresetFor(foot), g_s.fov);
}

// Tira a tremida das copias ativas (para elas voltarem a ser iguais ao submodo e o ReplaceCopies achar). Com g_lock.
void NeutralizeShake() {
    uint8_t* b = g_block;
    if (!b || !g_shakeHave) return;
    for (int i = 0; i < 2; ++i) {
        Submode* r = reinterpret_cast<Submode*>(b + (i + 1) * sizeof(Submode));
        if (std::memcmp(r, &g_shakeLast[i], sizeof(Submode)) == 0) *r = g_shakeBase[i];
    }
    g_shakeHave = false;
}

// Acha o bloco ativo da camera (uma vez; fica fixo na imagem do exe).
bool FindBlock() {
    HMODULE exe = GetModuleHandleW(nullptr);
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exe);
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const uint8_t*>(exe) + dos->e_lfanew);
    uintptr_t start = reinterpret_cast<uintptr_t>(exe), end = start + nt->OptionalHeader.SizeOfImage;
    int total = 0;
    uint8_t* found = nullptr;
    MEMORY_BASIC_INFORMATION mbi;
    for (uintptr_t p = start; p < end && VirtualQuery(reinterpret_cast<void*>(p), &mbi, sizeof(mbi));
         p = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize) {
        if (mbi.State != MEM_COMMIT || !Writable(mbi.Protect)) continue;
        uint8_t* b = static_cast<uint8_t*>(mbi.BaseAddress);
        uintptr_t ub = reinterpret_cast<uintptr_t>(b);
        size_t size = mbi.RegionSize;
        if (ub + size > end) size = end - ub;
        size_t skipB = g_listBegin > ub ? g_listBegin - ub : 0, skipE = g_listEnd > ub ? g_listEnd - ub : 0;
        int hits = 0;
        size_t off = camera_rules::FindActiveBlock(b, size, skipB, skipE, &hits);
        total += hits;
        if (hits) found = b + off;
    }
    if (total != 1) return false;
    g_block = found;
    LOG_I("[Camera] Bloco ativo da camera em 0x%p", found);
    return true;
}

// O jogo muda o angulo do submodo na troca de modo depois de copia-lo para o bloco ativo; a copia fica diferente da
// lista e o ReplaceCopies nao a reconhece. Aqui a copia "para" e refeita a partir do submodo em uso, como o jogo faz.
// Com g_lock. Devolve o submodo se corrigiu algo.
const Slot* SyncActive() {
    uint8_t* b = g_block;
    if (!b) return nullptr;
    // No meio da transicao o registro em uso e a mistura que o jogo calcula a cada quadro, ja na direcao do submodo da
    // lista. Escrever nele faria a camera pular para o fim da transicao e voltar (tremida).
    float blend;
    std::memcpy(&blend, b + camera_rules::kBlendFromBlock, sizeof(blend));
    if (!camera_rules::BlendDone(blend)) return nullptr;
    int32_t mode;
    std::memcpy(&mode, b + camera_rules::kModeFromBlock, sizeof(mode));
    if (mode < 0 || mode >= static_cast<int32_t>((g_listEnd - g_listBegin) / sizeof(Submode))) return nullptr;
    uintptr_t inUse = g_listBegin + mode * sizeof(Submode);
    for (const Slot& s : g_slots) {
        if (reinterpret_cast<uintptr_t>(s.p) != inUse) continue;
        if (std::memcmp(s.p, &s.written, sizeof(Submode)) != 0) return nullptr;  // o jogo acabou de regravar
        Submode* from = reinterpret_cast<Submode*>(b + sizeof(Submode));
        Submode* to = from + 1;
        bool shaken = g_shakeHave && std::memcmp(to, &g_shakeLast[1], sizeof(Submode)) == 0;
        if (std::memcmp(shaken ? &g_shakeBase[1] : to, &s.written, sizeof(Submode)) == 0) return nullptr;
        NeutralizeShake();
        bool resting = std::memcmp(from, to, sizeof(Submode)) == 0;  // sem transicao em andamento
        *to = s.written;
        if (resting) *from = s.written;
        return &s;
    }
    return nullptr;
}

// Reaplica o preset em todos os submodos (car: so os de carro; foot: so os a pe) e troca as copias ativas.
void Reapply(bool foot, bool car) {
    EnterCriticalSection(&g_lock);
    NeutralizeShake();
    std::vector<Submode> before;
    for (Slot& s : g_slots) {
        before.push_back(*s.p);
        if (s.car ? !car : !foot) continue;
        s.written = camera_rules::Apply(s.orig, SlotPreset(s));
        *s.p = s.written;
    }
    int n = ReplaceCopies(before);
    LeaveCriticalSection(&g_lock);
    LOG_D("[Camera] %d copias do submodo ativo atualizadas", n);
}

bool GameHasFocus() {
    DWORD pid = 0;
    HWND fg = GetForegroundWindow();
    if (fg) GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

bool Pressed(int key, bool* wasDown) {
    bool down = key && (GetAsyncKeyState(key) & 0x8000) != 0;
    bool hit = down && !*wasDown && GameHasFocus();
    *wasDown = down;
    return hit;
}

// Acha a lista de submodos e depois, a cada 50 ms, trata as teclas e reaplica o preset se o jogo regravou algum submodo.
// A tremida fica no OnFrame porque precisa mudar a cada quadro.
DWORD WINAPI Thread(void*) {
    int tries = 0;
    while (!Locate()) {
        if (++tries == 30) LOG_W("[Camera] Lista de submodos da camera ainda nao encontrada (continuo tentando)");
        Sleep(2000);
    }
    g_preset = g_s.startPreset;
    g_carStyle = g_s.carStyle;
    Reapply(true, true);
    if (g_preset) LOG_I("[Camera] Preset inicial: %s", kNames[g_preset]);
    if (g_carStyle) LOG_I("[Camera] Camera de carro: GTA 4");
    long recenterUses = 0;
    bool footDown = false, carDown = false;
    long rewrites = 0, carSyncs = 0;
    DWORD lastBlockTry = 0;
    for (;;) {
        if (!g_block && GetTickCount() - lastBlockTry > 2000) {
            lastBlockTry = GetTickCount();
            FindBlock();
        }
        if (Pressed(g_s.toggleKey, &footDown) | pad_shortcuts::Take(pad_shortcuts::kCameraPreset)) {
            g_preset = (g_preset + 1) % kPresets;
            Reapply(true, false);
            LOG_I("[Camera] Preset: %s", kNames[g_preset]);
            overlay::Notify(ui_lang::T("C\xE2mera a p\xE9: %s"), ui_lang::T(kNames[g_preset]));
        }
        if (Pressed(g_s.carToggleKey, &carDown) | pad_shortcuts::Take(pad_shortcuts::kCarCamera)) {
            g_carStyle = !g_carStyle;
            Reapply(false, true);
            LOG_I("[Camera] Camera de carro: %s", g_carStyle ? "GTA 4" : "original");
            overlay::Notify(ui_lang::T("C\xE2mera do carro: %s"), g_carStyle ? "GTA 4" : "ORIGINAL");
        }
        if (long uses = car_recenter::Uses(); uses != recenterUses) {
            if (!recenterUses) LOG_I("[Camera] Retorno automatico: o jogo pediu o tempo no carro e recebeu o do fix");
            recenterUses = uses;
        }
        // O jogo regrava submodos (tabela recarregada; ao entrar num veiculo grava a distancia e a altura dele no
        // submodo de carro e copia para o submodo ativo): guarda como original, reaplica e troca as copias.
        std::vector<Submode> before;
        bool changed = false;
        EnterCriticalSection(&g_lock);
        for (Slot& s : g_slots) {
            Submode cur = *s.p;
            before.push_back(cur);
            if (std::memcmp(&cur, &s.written, sizeof(Submode)) == 0) continue;
            if (camera_rules::IsSubmode(cur) && (s.car ? camera_rules::IsCar(cur) : camera_rules::IsOnFoot(cur)))
                s.orig = camera_rules::Recover(cur, s.written, s.orig);
            s.written = camera_rules::Apply(s.orig, SlotPreset(s));
            *s.p = s.written;
            changed = true;
            if (++rewrites <= 5) LOG_I("[Camera] O jogo regravou um submodo (%s); preset reaplicado", s.car ? "carro" : "a pe");
        }
        if (changed) {
            NeutralizeShake();
            ReplaceCopies(before);
        }
        const Slot* synced = SyncActive();
        LeaveCriticalSection(&g_lock);
        if (synced && synced->car && ++carSyncs <= 20)
            LOG_I("[Camera] Carro: camera em uso acertada (FOV %.0f, distancia %.2f; do jogo: %.0f, %.2f)",
                  synced->written.fov, synced->written.dist, synced->orig.fov, synced->orig.dist);
        Sleep(50);
    }
}

// Tremida do carro em velocidade. Com g_lock. Soma um desvio pequeno ao ponto olhado nas copias ativas; a base sem tremida
// fica em g_shakeBase e volta quando ela acaba. A velocidade sai da posicao da camera, suavizada em 0,3 s.
void UpdateShake() {
    uint8_t* b = g_block;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float pos[3];
    std::memcpy(pos, b + camera_rules::kBlockPosOffset, sizeof(pos));
    double dt = g_lastT.QuadPart ? double(now.QuadPart - g_lastT.QuadPart) / double(g_freq.QuadPart) : 0.0;
    g_lastT = now;
    if (dt > 0.0 && dt < 0.5) {
        float dx = pos[0] - g_pos[0], dz = pos[2] - g_pos[2];
        float inst = std::sqrt(dx * dx + dz * dz) / static_cast<float>(dt);
        if (std::isfinite(inst) && inst < 150.0f) {  // acima disso e teletransporte/corte
            float a = static_cast<float>(dt / (0.3 + dt));
            g_speed += (inst - g_speed) * a;
        }
    } else {
        g_speed = 0.0f;
    }
    std::memcpy(g_pos, pos, sizeof(pos));
    g_shakeT += dt;

    // Base atual das copias "de" e "para": se mudou desde a nossa escrita, foi o jogo (ou um preset).
    Submode* rec[2];
    for (int i = 0; i < 2; ++i) {
        rec[i] = reinterpret_cast<Submode*>(b + (i + 1) * sizeof(Submode));
        if (!g_shakeHave || std::memcmp(rec[i], &g_shakeLast[i], sizeof(Submode)) != 0) g_shakeBase[i] = *rec[i];
    }
    float amp = 0.0f;
    if (camera_rules::IsCar(g_shakeBase[1]))
        amp = camera_rules::ShakeAmplitude(g_speed, g_s.shakeStart / 3.6f, g_s.shakeFull / 3.6f, g_s.shakeAmount);
    static double nextLog = 0.0;
    if (g_shakeT >= nextLog && camera_rules::IsCar(g_shakeBase[1])) {
        nextLog = g_shakeT + 1.0;
        LOG_D("[Camera] Carro a %.0f km/h, tremida %.3f m", g_speed * 3.6f, amp);
    }
    bool on = amp > 0.0f;
    if (on != g_shakeOn) {
        g_shakeOn = on;
        LOG_D("[Camera] Tremida %s (%.0f km/h)", on ? "ligada" : "desligada", g_speed * 3.6f);
    }
    if (!on) {
        NeutralizeShake();
        return;
    }
    float x = 0.0f, y = 0.0f;
    camera_rules::ShakeOffset(g_shakeT, amp, &x, &y);
    for (int i = 0; i < 2; ++i) {
        Submode w = g_shakeBase[i];
        w.lookat[0] += x;
        w.lookat[1] += y;
        *rec[i] = w;
        g_shakeLast[i] = w;
    }
    g_shakeHave = true;
}

}  // namespace

void OnFrame() {
    if (!g_s.enabled || !g_s.shake || !g_block) return;
    if (!TryEnterCriticalSection(&g_lock)) return;  // a thread esta trocando preset: pula este quadro
    UpdateShake();
    LeaveCriticalSection(&g_lock);
}

void Configure(const Settings& s) {
    g_s = s;
    g_s.carStyle = g_s.carStyle ? 1 : 0;
    if (g_s.startPreset < 0 || g_s.startPreset >= kPresets) g_s.startPreset = 0;
}

bool Reload(const Settings& s) {
    if (!g_s.enabled) return !s.enabled;
    EnterCriticalSection(&g_lock);
    Settings n = s;
    n.enabled = true;
    n.carStyle = n.carStyle ? 1 : 0;
    if (n.startPreset < 0 || n.startPreset >= kPresets) n.startPreset = 0;
    bool styleChanged = n.carStyle != g_s.carStyle;
    g_s = n;
    if (!s.enabled) g_preset = 0, g_carStyle = 0, g_s.fov = 0.0f, g_s.carRecenter = 0;  // "desligar" = valores originais do jogo
    else if (styleChanged) g_carStyle = n.carStyle;
    LeaveCriticalSection(&g_lock);
    car_recenter::SetMode(g_s.carRecenter);
    car_slide::SetEnabled(g_s.carSlideCamera);
    Reapply(true, true);
    LOG_I("[Camera] Valores do ini aplicados ao vivo%s", s.enabled ? "" : " (camera original)");
    return true;
}

void Start() {
    if (!g_s.enabled) return;
    LOG_I("[Camera] Presets: longe (distancia x%.2f, FOV %+.0f), ombro (%.2f, distancia x%.2f, altura %+.2f); tecla 0x%02X",
          g_s.farDistance, g_s.farFov, g_s.shoulderOffset, g_s.shoulderDistance, g_s.shoulderHeight, g_s.toggleKey);
    LOG_I("[Camera] Carro GTA 4: distancia x%.2f, angulo x%.2f, altura %+.2f, FOV %+.0f; tecla 0x%02X", g_s.carDistance,
          g_s.carPitch, g_s.carHeight, g_s.carFov, g_s.carToggleKey);
    LOG_I("[Camera] FOV geral %+.0f; ombro volta ao normal correndo: %s; retorno automatico no carro: %s", g_s.fov,
          g_s.shoulderSprintReturn ? "sim" : "nao",
          g_s.carRecenter == 2 ? "nunca" : g_s.carRecenter == 1 ? "demora mais" : "original");
    car_recenter::SetMode(g_s.carRecenter);
    car_recenter::Start();
    car_slide::SetEnabled(g_s.carSlideCamera);
    car_slide::Start();
    InitializeCriticalSection(&g_lock);
    QueryPerformanceFrequency(&g_freq);
    if (g_s.shake)
        LOG_I("[Camera] Tremida no carro: de %.0f a %.0f km/h, ate %.2f m", g_s.shakeStart, g_s.shakeFull, g_s.shakeAmount);
    HANDLE t = CreateThread(nullptr, 0, Thread, nullptr, 0, nullptr);
    if (t) {
        SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL);
        CloseHandle(t);
    }
}

}  // namespace camera_fix
}  // namespace sr2fix
