#pragma once
#include <windows.h>

#include <string>

namespace sr2fix {

struct PeInfo {
    bool valid = false;
    bool is32Bit = false;
    bool steamStub = false;        // secao .bind presente
    bool largeAddressAware = false;
    DWORD timeDateStamp = 0;
    DWORD entryPointRva = 0;
    DWORD imageBase = 0;
    std::string sections;          // nomes separados por espaco
};

// Le o cabecalho PE de um modulo ja carregado (memoria).
PeInfo ReadPeInfo(HMODULE module);
// SHA-256 de um arquivo em hexadecimal maiusculo; vazio em caso de erro.
std::string Sha256File(const std::wstring& path, ULONGLONG* sizeOut);
std::string Narrow(const std::wstring& w);
std::wstring ModuleDir(HMODULE module);
// Registra no log: Windows, CPU, monitores, exe e modulos carregados.
void LogEnvironment();

}  // namespace sr2fix
