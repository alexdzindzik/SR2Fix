#pragma once
// Regra pura (testada em unit_tests) para ligar o evento ao arquivo que o jogo acabou de abrir.
#include <cstdint>

namespace sr2fix {
namespace io_rules {

// A rotina de abrir arquivo do jogo faz CreateFileA e, no modo assincrono, logo em seguida
// CreateEventW(NULL, TRUE, FALSE, NULL) e guarda o evento no objeto do arquivo. A rotina de fechar so
// fecha o arquivo; o evento vaza. Liga o evento ao arquivo quando: mesma thread (o chamador garante),
// evento anonimo, manual, nao sinalizado, sem atributos, e as duas chamadas saem da mesma funcao
// (enderecos de retorno a menos de 0x200 bytes um do outro).
inline bool IsFileEvent(uintptr_t fileRet, uintptr_t eventRet, bool hasAttrs, bool manual, bool initial, bool named) {
    if (!fileRet || !eventRet || hasAttrs || !manual || initial || named) return false;
    uintptr_t d = eventRet > fileRet ? eventRet - fileRet : fileRet - eventRet;
    return d < 0x200;
}

}  // namespace io_rules
}  // namespace sr2fix
