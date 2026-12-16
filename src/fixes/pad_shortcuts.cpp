#include "fixes/pad_shortcuts.h"

#include <windows.h>

#include <cstring>

#include "core/log.h"
#include "fixes/overlay.h"
#include "fixes/pad_rules.h"
#include "hooks/iat.h"

namespace sr2fix {
namespace pad_shortcuts {
namespace {

Settings g_s;
volatile LONG g_pending[kActionCount] = {};
pad_rules::ComboState g_state[4];
const char* const kNames[] = {"nada", "preset da camera", "camera de carro", "cores", "painel do overlay"};

struct XState {
    DWORD packet;
    WORD buttons;
    BYTE lt, rt;
    SHORT lx, ly, rx, ry;
};
typedef DWORD(WINAPI* XInputGetStateFn)(DWORD, XState*);
XInputGetStateFn o_GetState = nullptr;

void Fire(int action) {
    if (action <= kNone || action >= kActionCount) return;
    InterlockedExchange(&g_pending[action], 1);
    LOG_I("[Pad] Atalho: %s", kNames[action]);
}

// Entre o controle e o jogo: separa os atalhos (Back + D-pad) e o que o painel usa; o jogo recebe so o resto. A acao fica
// pendente e quem a executa e o modulo dono, na thread dele (Take).
DWORD WINAPI H_XInputGetState(DWORD index, XState* st) {
    DWORD r = o_GetState(index, st);
    static volatile LONG calls = 0;
    if (InterlockedIncrement(&calls) == 1)
        LOG_I("[Pad] O jogo le o controle pelo XInputGetState (controle %lu: %s)", index,
              r == ERROR_SUCCESS ? "conectado" : "nao conectado");
    if (r != ERROR_SUCCESS || !st || index >= 4) return r;
    uint16_t fired = 0;
    WORD before = st->buttons;
    if (g_s.enabled) st->buttons = pad_rules::Process(g_state[index], before, GetTickCount(), &fired);
    st->buttons = overlay::FilterPad(index, st->buttons);  // painel aberto: navegacao nao chega ao jogo
    if (st->buttons != before) ++st->packet;  // o jogo pode ignorar estados com o mesmo numero de pacote
    if (fired & pad_rules::kUp) Fire(g_s.up);
    if (fired & pad_rules::kDown) Fire(g_s.down);
    if (fired & pad_rules::kLeft) Fire(g_s.left);
    if (fired & pad_rules::kRight) Fire(g_s.right);
    return r;
}

}  // namespace

int ParseAction(const char* name) {
    if (!name) return -1;
    if (_stricmp(name, "none") == 0 || _stricmp(name, "nada") == 0 || !*name) return kNone;
    if (_stricmp(name, "camera") == 0) return kCameraPreset;
    if (_stricmp(name, "carcamera") == 0) return kCarCamera;
    if (_stricmp(name, "color") == 0 || _stricmp(name, "cores") == 0) return kColor;
    if (_stricmp(name, "overlay") == 0 || _stricmp(name, "painel") == 0) return kOverlay;
    return -1;
}

void Configure(const Settings& s) { g_s = s; }

bool Reload(const Settings& s) {
    if (!o_GetState) return !s.enabled;  // desvio nao instalado: ligar so reabrindo o jogo
    g_s = s;  // enabled=0 desliga os atalhos (o desvio passa direto)
    return true;
}

void Start() {
    if (!g_s.enabled && !overlay::Enabled()) return;
    void* orig = nullptr;
    if (!HookIat(GetModuleHandleW(nullptr), "XINPUT1_3.dll", "XInputGetState",
                 reinterpret_cast<void*>(&H_XInputGetState), &orig) ||
        !orig) {
        LOG_W("[Pad] XInputGetState do jogo nao encontrado (xinput1_3); atalhos do controle desligados");
        return;
    }
    if (orig != reinterpret_cast<void*>(&H_XInputGetState)) o_GetState = reinterpret_cast<XInputGetStateFn>(orig);
    if (!g_s.enabled) {
        LOG_I("[Pad] Atalhos desligados; XInputGetState desviado so para o painel do overlay");
        return;
    }
    LOG_I("[Pad] Atalhos com Back segurado: cima=%s, baixo=%s, esquerda=%s, direita=%s", kNames[g_s.up],
          kNames[g_s.down], kNames[g_s.left], kNames[g_s.right]);
}

bool Take(Action a) {
    if (a <= kNone || a >= kActionCount) return false;
    return InterlockedExchange(&g_pending[a], 0) != 0;
}

}  // namespace pad_shortcuts
}  // namespace sr2fix
