#include "core/log.h"

#include <cstdarg>
#include <cstdio>

namespace sr2fix {
namespace log {
namespace {

HANDLE g_file = INVALID_HANDLE_VALUE;
LogLevel g_level = LogLevel::Info;
CRITICAL_SECTION g_lock;
volatile LONG g_lockInit = 0;

void EnsureLock() {
    if (InterlockedCompareExchange(&g_lockInit, 1, 0) == 0) {
        InitializeCriticalSection(&g_lock);
        InterlockedExchange(&g_lockInit, 2);
    }
    while (g_lockInit != 2) YieldProcessor();
}

}  // namespace

int FormatLine(char* out, size_t outSize, const SYSTEMTIME& t, DWORD tid, LogLevel level, const char* msg) {
    int n = _snprintf_s(out, outSize, _TRUNCATE, "[%04u-%02u-%02u %02u:%02u:%02u.%03u][T%5lu][%-5s] %s\r\n",
                        t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds,
                        static_cast<unsigned long>(tid), LogLevelName(level), msg);
    if (n < 0) {  // truncado: garante a quebra de linha no fim
        n = static_cast<int>(outSize) - 1;
        if (n >= 2) { out[n - 2] = '\r'; out[n - 1] = '\n'; }
        out[n] = '\0';
    }
    return n;
}

bool Open(const std::wstring& path, LogLevel level) {
    EnsureLock();
    EnterCriticalSection(&g_lock);
    if (g_file != INVALID_HANDLE_VALUE) CloseHandle(g_file);
    std::wstring prev = path;
    size_t dot = prev.find_last_of(L'.');
    prev = (dot == std::wstring::npos ? prev : prev.substr(0, dot)) + L".prev.log";
    MoveFileExW(path.c_str(), prev.c_str(), MOVEFILE_REPLACE_EXISTING);
    // Sem buffer na aplicacao: cada linha vai direto para o arquivo, entao nada se perde num crash.
    g_file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
    g_level = level;
    bool ok = g_file != INVALID_HANDLE_VALUE;
    LeaveCriticalSection(&g_lock);
    return ok;
}

void Close() {
    EnsureLock();
    EnterCriticalSection(&g_lock);
    if (g_file != INVALID_HANDLE_VALUE) { CloseHandle(g_file); g_file = INVALID_HANDLE_VALUE; }
    LeaveCriticalSection(&g_lock);
}

bool IsOpen() { return g_file != INVALID_HANDLE_VALUE; }

void Write(LogLevel level, const char* fmt, ...) {
    if (g_file == INVALID_HANDLE_VALUE || level > g_level) return;
    char msg[1536];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf_s(msg, sizeof(msg), _TRUNCATE, fmt, ap);
    va_end(ap);
    SYSTEMTIME t;
    GetLocalTime(&t);
    char line[1700];
    int n = FormatLine(line, sizeof(line), t, GetCurrentThreadId(), level, msg);
    EnsureLock();
    EnterCriticalSection(&g_lock);
    if (g_file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(g_file, line, static_cast<DWORD>(n), &written, nullptr);
    }
    LeaveCriticalSection(&g_lock);
}

}  // namespace log
}  // namespace sr2fix
