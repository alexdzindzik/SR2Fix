#include "core/crash.h"

#include <dbghelp.h>
#include <intrin.h>

#include <algorithm>
#include <vector>

#include "core/log.h"
#include "util/sysinfo.h"

namespace sr2fix {
namespace crash {
namespace {

Config g_cfg;
std::wstring g_dir;
LPTOP_LEVEL_EXCEPTION_FILTER g_chained = nullptr;  // filtro que o jogo tentou instalar
volatile LONG g_inFilter = 0;
volatile LONG g_firstChanceCount = 0;

bool IsSevere(DWORD code) {
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION:
        case EXCEPTION_ILLEGAL_INSTRUCTION:
        case EXCEPTION_PRIV_INSTRUCTION:
        case EXCEPTION_STACK_OVERFLOW:
        case EXCEPTION_INT_DIVIDE_BY_ZERO:
        case EXCEPTION_IN_PAGE_ERROR:
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
        case 0xC0000374:  // STATUS_HEAP_CORRUPTION
        case 0xC0000409:  // STATUS_STACK_BUFFER_OVERRUN
            return true;
        default:
            return false;
    }
}

// "modulo.dll+0x1234" para um endereco.
void DescribeAddress(const void* addr, char* out, size_t outSize) {
    HMODULE mod = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           static_cast<LPCWSTR>(addr), &mod) && mod) {
        wchar_t path[MAX_PATH];
        DWORD n = GetModuleFileNameW(mod, path, MAX_PATH);
        const wchar_t* name = path;
        for (DWORD i = 0; i < n; ++i) if (path[i] == L'\\') name = path + i + 1;
        _snprintf_s(out, outSize, _TRUNCATE, "%ls+0x%lX", name,
                    static_cast<unsigned long>(reinterpret_cast<const BYTE*>(addr) - reinterpret_cast<BYTE*>(mod)));
    } else {
        _snprintf_s(out, outSize, _TRUNCATE, "0x%p (fora de modulos)", addr);
    }
}

bool Readable(const void* p, size_t n) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(p, &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
    return reinterpret_cast<const BYTE*>(p) + n <= reinterpret_cast<const BYTE*>(mbi.BaseAddress) + mbi.RegionSize;
}

bool InExecutableImage(DWORD addr) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<void*>(addr), &mbi, sizeof(mbi))) return false;
    return mbi.Type == MEM_IMAGE &&
           (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
}

void LogException(EXCEPTION_POINTERS* ep, const char* kind) {
    const EXCEPTION_RECORD* er = ep->ExceptionRecord;
    const CONTEXT* c = ep->ContextRecord;
    char where[300];
    DescribeAddress(er->ExceptionAddress, where, sizeof(where));
    LOG_E("%s: codigo 0x%08lX em %s", kind, er->ExceptionCode, where);
    if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
        const char* op = er->ExceptionInformation[0] == 0 ? "leitura" : er->ExceptionInformation[0] == 1 ? "escrita" : "execucao (DEP)";
        LOG_E("  violacao de acesso: %s em 0x%08lX", op, static_cast<unsigned long>(er->ExceptionInformation[1]));
    }
    LOG_E("  EAX=%08lX EBX=%08lX ECX=%08lX EDX=%08lX ESI=%08lX EDI=%08lX", c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi);
    LOG_E("  EIP=%08lX ESP=%08lX EBP=%08lX EFL=%08lX", c->Eip, c->Esp, c->Ebp, c->EFlags);
}

void LogStack(const CONTEXT* c) {
    // 1) cadeia de EBP (vale quando o codigo usa frame pointer)
    DWORD ebp = c->Ebp;
    for (int i = 0; i < 24 && ebp && Readable(reinterpret_cast<void*>(ebp), 8); ++i) {
        DWORD ret = reinterpret_cast<DWORD*>(ebp)[1];
        if (!ret) break;
        char where[300];
        DescribeAddress(reinterpret_cast<void*>(ret), where, sizeof(where));
        LOG_E("  frame %2d: %s", i, where);
        DWORD next = reinterpret_cast<DWORD*>(ebp)[0];
        if (next <= ebp) break;
        ebp = next;
    }
    // 2) varredura da pilha: valores que apontam para codigo (pega funcoes sem frame pointer)
    DWORD esp = c->Esp;
    int found = 0;
    for (int i = 0; i < 512 && found < 24; ++i) {
        DWORD* slot = reinterpret_cast<DWORD*>(esp) + i;
        if (!Readable(slot, 4)) break;
        if (InExecutableImage(*slot)) {
            char where[300];
            DescribeAddress(reinterpret_cast<void*>(*slot), where, sizeof(where));
            LOG_E("  pilha[ESP+0x%03X]: %s", i * 4, where);
            ++found;
        }
    }
}

void PruneDumps() {
    std::vector<std::wstring> files;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((g_dir + L"\\SR2_*.dmp").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do { files.push_back(fd.cFileName); } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(files.begin(), files.end());  // nome tem data/hora: ordem alfabetica = cronologica
    while (static_cast<int>(files.size()) >= g_cfg.crashMaxDumps) {
        DeleteFileW((g_dir + L"\\" + files.front()).c_str());
        files.erase(files.begin());
    }
}

struct DumpJob {
    EXCEPTION_POINTERS* ep;
    DWORD threadId;
    std::wstring path;
    bool ok;
};

// Grava o minidump fora da thread que quebrou. O dbghelp so e carregado aqui, na hora do crash.
DWORD WINAPI DumpThread(LPVOID param) {
    auto job = static_cast<DumpJob*>(param);
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    HMODULE dbg = LoadLibraryW((std::wstring(sys) + L"\\dbghelp.dll").c_str());
    if (!dbg) return 0;
    typedef BOOL(WINAPI * WriteDumpFn)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION,
                                       PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);
    auto write = reinterpret_cast<WriteDumpFn>(GetProcAddress(dbg, "MiniDumpWriteDump"));
    if (!write) return 0;
    CreateDirectoryW(g_dir.c_str(), nullptr);
    PruneDumps();
    HANDLE f = CreateFileW(job->path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return 0;
    MINIDUMP_EXCEPTION_INFORMATION mei{};
    mei.ThreadId = job->threadId;
    mei.ExceptionPointers = job->ep;
    mei.ClientPointers = FALSE;
    auto type = static_cast<MINIDUMP_TYPE>(
        g_cfg.crashFullDump ? (MiniDumpWithFullMemory | MiniDumpWithHandleData | MiniDumpWithThreadInfo |
                               MiniDumpWithUnloadedModules)
                            : (MiniDumpWithDataSegs | MiniDumpWithHandleData | MiniDumpWithThreadInfo |
                               MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithUnloadedModules));
    job->ok = write(GetCurrentProcess(), GetCurrentProcessId(), f, type, &mei, nullptr, nullptr) != FALSE;
    CloseHandle(f);
    return 0;
}

// Ve toda excecao antes do jogo. So registra: a maioria dessas o jogo trata sozinho e nao vira crash.
LONG CALLBACK VectoredHandler(EXCEPTION_POINTERS* ep) {
    if (!IsSevere(ep->ExceptionRecord->ExceptionCode)) return EXCEPTION_CONTINUE_SEARCH;
    LONG n = InterlockedIncrement(&g_firstChanceCount);
    if (n <= g_cfg.crashFirstChanceLimit) {
        char where[300];
        DescribeAddress(ep->ExceptionRecord->ExceptionAddress, where, sizeof(where));
        LOG_W("Excecao de primeira chance 0x%08lX em %s (pode ser tratada pelo jogo; %ld/%d)",
              ep->ExceptionRecord->ExceptionCode, where, n, g_cfg.crashFirstChanceLimit);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

// Crash de verdade: pilha no log, minidump, e depois o filtro do proprio jogo, se ele tiver um. g_inFilter evita repetir
// quando a propria coleta quebra.
LONG WINAPI UnhandledFilter(EXCEPTION_POINTERS* ep) {
    if (InterlockedCompareExchange(&g_inFilter, 1, 0) != 0) return EXCEPTION_CONTINUE_SEARCH;
    LogException(ep, "CRASH (excecao nao tratada)");
    LogStack(ep->ContextRecord);

    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t name[64];
    swprintf_s(name, L"\\SR2_%04u%02u%02u_%02u%02u%02u.dmp", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    DumpJob job{ep, GetCurrentThreadId(), g_dir + name, false};
    // O dump e escrito por outra thread: funciona mesmo com a pilha estourada (stack overflow).
    HANDLE th = CreateThread(nullptr, 256 * 1024, DumpThread, &job, 0, nullptr);
    if (th) {
        WaitForSingleObject(th, 60000);
        CloseHandle(th);
    }
    if (job.ok) LOG_E("Minidump salvo em %s", Narrow(job.path).c_str());
    else LOG_E("Falha ao gravar o minidump (%lu)", GetLastError());

    LONG result = EXCEPTION_CONTINUE_SEARCH;
    if (g_chained) {
        LOG_I("Chamando o filtro de crash original do jogo (0x%p)", g_chained);
        result = g_chained(ep);
    }
    return result;
}

}  // namespace

void Install(const Config& cfg, const std::wstring& crashDir) {
    g_cfg = cfg;
    g_dir = crashDir;
    if (!cfg.crashEnabled) return;
    if (cfg.crashFirstChanceLimit > 0) AddVectoredExceptionHandler(1, VectoredHandler);
    SetUnhandledExceptionFilter(UnhandledFilter);
}

// O jogo instalaria o filtro dele por cima do nosso. Aqui o dele e so guardado e chamado no fim do UnhandledFilter.
LPTOP_LEVEL_EXCEPTION_FILTER WINAPI GuardedSetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER filter) {
    char where[300];
    DescribeAddress(_ReturnAddress(), where, sizeof(where));
    LOG_I("SetUnhandledExceptionFilter(0x%p) chamado de %s; mantendo o nosso filtro e encadeando o pedido", filter, where);
    LPTOP_LEVEL_EXCEPTION_FILTER prev = g_chained;
    g_chained = (filter == UnhandledFilter) ? nullptr : filter;
    return prev;
}

}  // namespace crash
}  // namespace sr2fix
