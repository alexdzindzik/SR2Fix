#include "util/sysinfo.h"

#include <bcrypt.h>
#include <intrin.h>
#include <tlhelp32.h>

#include <cstring>

#include "core/patch_rules.h"
#include "core/log.h"

namespace sr2fix {

std::string Narrow(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &s[0], n, nullptr, nullptr);
    return s;
}

std::wstring ModuleDir(HMODULE module) {
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(module, buf, static_cast<DWORD>(_countof(buf)));
    std::wstring p(buf, n);
    size_t slash = p.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : p.substr(0, slash);
}

PeInfo ReadPeInfo(HMODULE module) {
    PeInfo info;
    auto base = reinterpret_cast<BYTE*>(module);
    auto dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (!base || dos->e_magic != IMAGE_DOS_SIGNATURE) return info;
    auto nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return info;
    info.valid = true;
    info.is32Bit = nt->FileHeader.Machine == IMAGE_FILE_MACHINE_I386;
    info.largeAddressAware = (nt->FileHeader.Characteristics & IMAGE_FILE_LARGE_ADDRESS_AWARE) != 0;
    info.timeDateStamp = nt->FileHeader.TimeDateStamp;
    info.entryPointRva = nt->OptionalHeader.AddressOfEntryPoint;
    info.imageBase = nt->OptionalHeader.ImageBase;
    auto sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        char name[9] = {};
        std::memcpy(name, sec[i].Name, 8);
        if (!info.sections.empty()) info.sections += ' ';
        info.sections += name;
        if (std::strcmp(name, ".bind") == 0) info.steamStub = true;
    }
    return info;
}

std::string Sha256File(const std::wstring& path, ULONGLONG* sizeOut) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::string hex;
    ULONGLONG total = 0;
    if (BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0)) &&
        BCRYPT_SUCCESS(BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0))) {
        static BYTE buf[1 << 16];
        DWORD read = 0;
        bool ok = true;
        while (ReadFile(f, buf, sizeof(buf), &read, nullptr) && read) {
            if (!BCRYPT_SUCCESS(BCryptHashData(hash, buf, read, 0))) { ok = false; break; }
            total += read;
        }
        BYTE digest[32];
        if (ok && BCRYPT_SUCCESS(BCryptFinishHash(hash, digest, sizeof(digest), 0))) {
            static const char* hx = "0123456789ABCDEF";
            for (BYTE b : digest) { hex += hx[b >> 4]; hex += hx[b & 15]; }
        }
    }
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    CloseHandle(f);
    if (sizeOut) *sizeOut = total;
    return hex;
}

namespace {

void LogWindows() {
    typedef LONG(WINAPI * RtlGetVersionFn)(OSVERSIONINFOW*);
    OSVERSIONINFOW v{};
    v.dwOSVersionInfoSize = sizeof(v);
    auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"));
    if (fn) fn(&v);
    DWORD ubr = 0, sz = sizeof(ubr);
    RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"UBR", RRF_RT_REG_DWORD,
                 nullptr, &ubr, &sz);
    wchar_t disp[64] = L"?";
    DWORD dsz = sizeof(disp);
    RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"DisplayVersion",
                 RRF_RT_REG_SZ, nullptr, disp, &dsz);
    BOOL wow = FALSE;
    IsWow64Process(GetCurrentProcess(), &wow);
    LOG_I("Windows %lu.%lu build %lu.%lu (%s)%s", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber, ubr,
          Narrow(disp).c_str(), wow ? ", processo 32-bit em Windows 64-bit" : "");
}

void LogCpuMemory() {
    int r[4] = {};
    char brand[49] = {};
    __cpuid(r, 0x80000000);
    if (static_cast<unsigned>(r[0]) >= 0x80000004) {
        for (int i = 0; i < 3; ++i) {
            __cpuid(r, 0x80000002 + i);
            std::memcpy(brand + i * 16, r, 16);
        }
    }
    SYSTEM_INFO si{};
    GetNativeSystemInfo(&si);
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatusEx(&ms);
    LOG_I("CPU: %s (%lu processadores logicos)", brand, si.dwNumberOfProcessors);
    LOG_I("RAM fisica: %llu MB; espaco de enderecos do processo: %llu MB (livre %llu MB)",
          ms.ullTotalPhys >> 20, ms.ullTotalVirtual >> 20, ms.ullAvailVirtual >> 20);
}

BOOL CALLBACK MonitorProc(HMONITOR mon, HDC, LPRECT, LPARAM) {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return TRUE;
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm);
    LOG_I("Monitor %s: %ldx%ld @ %lu Hz, posicao (%ld,%ld)%s", Narrow(mi.szDevice).c_str(),
          mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, dm.dmDisplayFrequency,
          mi.rcMonitor.left, mi.rcMonitor.top, (mi.dwFlags & MONITORINFOF_PRIMARY) ? " [principal]" : "");
    return TRUE;
}

void LogExe() {
    HMODULE exe = GetModuleHandleW(nullptr);
    wchar_t path[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(exe, path, static_cast<DWORD>(_countof(path)));
    std::wstring p(path, n);
    ULONGLONG size = 0;
    std::string sha = Sha256File(p, &size);
    PeInfo pe = ReadPeInfo(exe);
    LOG_I("Exe: %s", Narrow(p).c_str());
    LOG_I("Exe: %llu bytes, SHA-256 %s", size, sha.empty() ? "(falhou)" : sha.c_str());
    LOG_I("Exe: %s, timestamp 0x%08lX, entry RVA 0x%08lX, base 0x%08lX (carregado em 0x%p)",
          pe.is32Bit ? "x86" : "NAO x86", pe.timeDateStamp, pe.entryPointRva, pe.imageBase, exe);
    LOG_I("Exe: secoes [%s]; SteamStub %s; Large Address Aware %s", pe.sections.c_str(),
          pe.steamStub ? "detectado (.bind)" : "nao detectado", pe.largeAddressAware ? "LIGADO (4 GB)" : "desligado (2 GB)");
    patch_rules::Exe kind = patch_rules::IdentifyExe(sha.c_str(), pe.timeDateStamp);
    if (kind == patch_rules::Exe::Unknown)
        LOG_W("Exe: executavel %s. O fix so foi testado nos exes da Steam e da GOG; cada patch continua exigindo a sua "
              "assinatura exata, entao o que nao bater fica desligado sozinho (veja as linhas [Patch] deste log)",
              patch_rules::ExeName(kind));
    else LOG_I("Exe: executavel reconhecido: %s", patch_rules::ExeName(kind));
}

void LogModules() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) { LOG_W("Nao foi possivel listar os modulos (%lu)", GetLastError()); return; }
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    int count = 0;
    bool overlay = false;
    for (BOOL ok = Module32FirstW(snap, &me); ok; ok = Module32NextW(snap, &me)) {
        ++count;
        if (_wcsicmp(me.szModule, L"gameoverlayrenderer.dll") == 0) overlay = true;
        LOG_D("Modulo 0x%p %8lu %s", me.modBaseAddr, me.modBaseSize, Narrow(me.szExePath).c_str());
    }
    CloseHandle(snap);
    LOG_I("%d modulos carregados; overlay da Steam (gameoverlayrenderer.dll): %s", count,
          overlay ? "carregado" : "ainda nao carregado");
}

}  // namespace

void LogEnvironment() {
    LogWindows();
    LogCpuMemory();
    EnumDisplayMonitors(nullptr, nullptr, MonitorProc, 0);
    LogExe();
    LogModules();
}

}  // namespace sr2fix
