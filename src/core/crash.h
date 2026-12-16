#pragma once
#include <windows.h>

#include <string>

#include "core/config.h"

namespace sr2fix {
namespace crash {

// Instala o handler vetorizado (log de excecoes graves de primeira chance) e o filtro
// de excecao nao tratada (log detalhado + minidump em crashDir).
void Install(const Config& cfg, const std::wstring& crashDir);

// Substituto de SetUnhandledExceptionFilter para quem chama pelo IAT: guarda o filtro
// pedido (chamado depois do nosso) e mantem o nosso instalado.
LPTOP_LEVEL_EXCEPTION_FILTER WINAPI GuardedSetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER filter);

}  // namespace crash
}  // namespace sr2fix
