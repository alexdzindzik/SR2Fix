#include "fixes/car_recenter.h"

#include <windows.h>

#include "core/log.h"
#include "core/patch.h"

namespace sr2fix {
namespace car_recenter {
namespace {

volatile LONG g_holdMs = 0;  // 0 = tempo do jogo
volatile LONG g_uses = 0;
void* volatile g_orig = nullptr;

// A funcao do jogo recebe o objeto em edi, nao tem argumentos na pilha e devolve os ms em eax (eax, ecx e edx livres).
__declspec(naked) void Hook() {
    __asm {
        mov eax, g_holdMs
        test eax, eax
        jz original
        test edi, edi
        jz original
        cmp dword ptr [edi + 4Ch], 5
        jne original
        lock inc g_uses
        ret
    original:
        jmp g_orig
    }
}

}  // namespace

void SetMode(int mode) { InterlockedExchange(&g_holdMs, HoldMs(mode)); }

long Uses() { return g_uses; }

void Start() {
    int hits = 0;
    uintptr_t fn = patch::FindUnique("Camera", "tempo do retorno automatico", kPattern, kMask, sizeof(kPattern), &hits);
    if (!fn) {
        LOG_W("[Camera] Funcao do retorno automatico no carro nao encontrada (%d ocorrencias); CarRecenter sem efeito", hits);
        return;
    }
    // Se o jogo chamar a funcao entre a escrita do desvio e a atribuicao abaixo, Hook volta para fn (que volta para Hook)
    // ate g_orig apontar para o trampolim: espera alguns ciclos em vez de pular para um endereco nulo.
    g_orig = reinterpret_cast<void*>(fn);
    void* t = patch::Detour("Camera", "Tempo do retorno automatico no carro", fn, kPrologue, reinterpret_cast<void*>(&Hook));
    if (!t) {
        LOG_W("[Camera] Nao foi possivel desviar a funcao do retorno automatico em 0x%08X", static_cast<unsigned>(fn));
        return;
    }
    g_orig = t;
    LOG_I("[Camera] Retorno automatico no carro em 0x%08X: %s", static_cast<unsigned>(fn),
          g_holdMs ? "tempo do fix" : "original do jogo");
}

}  // namespace car_recenter
}  // namespace sr2fix
