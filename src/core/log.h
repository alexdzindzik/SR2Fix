#pragma once
#include <windows.h>

#include <string>

#include "core/config.h"

namespace sr2fix {
namespace log {

// Abre o log. O log anterior vira <nome>.prev.log.
bool Open(const std::wstring& path, LogLevel level);
void Close();
bool IsOpen();
void Write(LogLevel level, const char* fmt, ...);
// Formata uma linha completa (exposto para os testes). Retorna o tamanho escrito em out.
int FormatLine(char* out, size_t outSize, const SYSTEMTIME& t, DWORD tid, LogLevel level, const char* msg);

}  // namespace log
}  // namespace sr2fix

#define LOG_E(...) ::sr2fix::log::Write(::sr2fix::LogLevel::Error, __VA_ARGS__)
#define LOG_W(...) ::sr2fix::log::Write(::sr2fix::LogLevel::Warn, __VA_ARGS__)
#define LOG_I(...) ::sr2fix::log::Write(::sr2fix::LogLevel::Info, __VA_ARGS__)
#define LOG_D(...) ::sr2fix::log::Write(::sr2fix::LogLevel::Debug, __VA_ARGS__)
