#include "fixes/kbm_watch.h"

#include <windows.h>

#include "core/log.h"
#include "fixes/kbm_rules.h"

namespace sr2fix {
namespace kbm_watch {
namespace {

// GUID_SysKeyboard / GUID_SysMouse (dinput.h), sem depender do SDK do DirectInput.
const GUID kSysKeyboard = {0x6F1D2B61, 0xD5A0, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
const GUID kSysMouse = {0x6F1D2B60, 0xD5A0, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};

struct ObjData {  // DIDEVICEOBJECTDATA (DirectInput 8)
    DWORD ofs, data, timeStamp, sequence;
    UINT_PTR appData;
};

typedef HRESULT(WINAPI* CreateDeviceFn)(void*, const GUID&, void**, void*);
typedef HRESULT(WINAPI* GetStateFn)(void*, DWORD, void*);
typedef HRESULT(WINAPI* GetDataFn)(void*, DWORD, ObjData*, DWORD*, DWORD);

CreateDeviceFn o_CreateDevice = nullptr;
GetStateFn o_GetState = nullptr;
GetDataFn o_GetData = nullptr;
void* volatile g_keyboard = nullptr;
void* volatile g_mouse = nullptr;
volatile LONG g_seen = 0;
volatile LONG g_last = 0;

uint8_t g_prevKeys[256] = {};
kbm_rules::MouseTravel g_travel;
volatile LONG g_notes = 0;

// Registra uso real. As 20 primeiras vezes vao para o log com o motivo (para achar falso positivo), depois 1 a 500.
void Note(const char* why, int key) {
    InterlockedExchange(&g_last, static_cast<LONG>(GetTickCount() | 1));
    LONG n = InterlockedIncrement(&g_notes);
    if (n <= 20 || n % 500 == 0) {
        if (key >= 0) LOG_I("[Prompts] Teclado/mouse em uso (%ld): tecla DIK 0x%02X", n, key);
        else LOG_I("[Prompts] Teclado/mouse em uso (%ld): %s", n, why);
    }
}

bool PatchSlot(void** vt, int slot, void* hook, void** orig) {
    DWORD old = 0;
    if (!VirtualProtect(&vt[slot], sizeof(void*), PAGE_READWRITE, &old)) return false;
    *orig = vt[slot];
    vt[slot] = hook;
    VirtualProtect(&vt[slot], sizeof(void*), old, &old);
    return true;
}

// So observa o que o DirectInput entregou ao jogo (estado completo); nada e alterado.
HRESULT WINAPI H_GetState(void* self, DWORD size, void* data) {
    HRESULT hr = o_GetState(self, size, data);
    if (SUCCEEDED(hr) && data) {
        const uint8_t* st = static_cast<const uint8_t*>(data);
        if (self == g_keyboard && size <= sizeof(g_prevKeys)) {
            InterlockedExchange(&g_seen, 1);
            int key = kbm_rules::KeyPressed(g_prevKeys, st, size);
            if (key >= 0) Note(nullptr, key);
        } else if (self == g_mouse) {
            InterlockedExchange(&g_seen, 1);
            if (const char* why = kbm_rules::MouseState(g_travel, st, size, GetTickCount())) Note(why, -1);
        }
    }
    return hr;
}

// Igual ao H_GetState, para quem le por eventos. Basta um evento real por leitura.
HRESULT WINAPI H_GetData(void* self, DWORD itemSize, ObjData* items, DWORD* inOut, DWORD flags) {
    HRESULT hr = o_GetData(self, itemSize, items, inOut, flags);
    bool kb = self == g_keyboard, mouse = self == g_mouse;
    if (SUCCEEDED(hr) && (kb || mouse)) {
        InterlockedExchange(&g_seen, 1);
        if (items && inOut && itemSize >= 8) {
            const uint8_t* p = reinterpret_cast<const uint8_t*>(items);
            for (DWORD i = 0; i < *inOut; ++i, p += itemSize) {
                DWORD ofs = *reinterpret_cast<const DWORD*>(p), val = *reinterpret_cast<const DWORD*>(p + 4);
                if (kb) {
                    if (kbm_rules::KeyboardEvent(ofs, val)) {
                        Note(nullptr, static_cast<int>(ofs & 0xFF));
                        break;
                    }
                } else if (const char* why = kbm_rules::MouseEvent(g_travel, ofs, val, GetTickCount())) {
                    Note(why, -1);
                    break;
                }
            }
        }
    }
    return hr;
}

// Guarda quais objetos sao o teclado e o mouse do jogo e desvia a leitura deles (GetDeviceState = 9, GetDeviceData = 10).
HRESULT WINAPI H_CreateDevice(void* self, const GUID& guid, void** out, void* outer) {
    HRESULT hr = o_CreateDevice(self, guid, out, outer);
    if (FAILED(hr) || !out || !*out) return hr;
    bool kb = IsEqualGUID(guid, kSysKeyboard) != 0, mouse = IsEqualGUID(guid, kSysMouse) != 0;
    if (!kb && !mouse) return hr;
    if (kb) g_keyboard = *out;
    else g_mouse = *out;
    InterlockedExchange(&g_seen, 1);  // o jogo tem teclado/mouse pelo DirectInput: GetLastInputInfo nao vale mais
    // Teclado e mouse usam a mesma classe no dinput8.dll: a vtable e uma so, desviada uma vez.
    void** vt = *reinterpret_cast<void***>(*out);
    if (!o_GetState) {
        bool ok = PatchSlot(vt, 9, reinterpret_cast<void*>(&H_GetState), reinterpret_cast<void**>(&o_GetState)) &&
                  PatchSlot(vt, 10, reinterpret_cast<void*>(&H_GetData), reinterpret_cast<void**>(&o_GetData));
        if (!ok) LOG_W("[Prompts] Nao foi possivel observar o teclado/mouse do DirectInput");
    } else if (vt[9] != reinterpret_cast<void*>(&H_GetState)) {
        LOG_W("[Prompts] Dispositivo DirectInput com outra vtable; teclado/mouse dele nao observado");
    }
    LOG_I("[Prompts] DirectInput: %s criado; uso real dele decide teclado x controle", kb ? "teclado" : "mouse");
    return hr;
}

}  // namespace

void OnDirectInput(void* di) {
    if (!di || o_CreateDevice) return;
    void** vt = *reinterpret_cast<void***>(di);
    if (!PatchSlot(vt, 3, reinterpret_cast<void*>(&H_CreateDevice), reinterpret_cast<void**>(&o_CreateDevice)))
        LOG_W("[Prompts] Nao foi possivel desviar IDirectInput8::CreateDevice");
}

bool Seen() { return g_seen != 0; }
uint32_t LastActivity() { return static_cast<uint32_t>(g_last); }

}  // namespace kbm_watch
}  // namespace sr2fix
