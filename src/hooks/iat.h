#pragma once
#include <windows.h>

namespace sr2fix {

// Troca uma entrada da tabela de imports (IAT) de `module`.
// Procura pelo nome do import e, se a tabela de nomes nao existir, pelo endereco atual da funcao.
// Retorna true e preenche *original quando a entrada foi trocada (ou ja apontava para o hook).
bool HookIat(HMODULE module, const char* dllName, const char* funcName, void* hook, void** original);

// true se a entrada ainda aponta para `hook` (o SteamStub pode reescrever a IAT depois).
bool IatPointsTo(HMODULE module, const char* dllName, const char* funcName, void* hook);

}  // namespace sr2fix
