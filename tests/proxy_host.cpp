// Host de teste: simula o jogo carregando o proxy a partir de uma pasta temporaria.
//   proxy_host load  <dinput8.dll> <sr2fix.ini> <config>   -> carrega, chama DirectInput8Create, confere o log
//   proxy_host crash <dinput8.dll> <sr2fix.ini> <config>   -> (so Debug) confere se o crash gera log + minidump
//   proxy_host child <pasta>                               -> processo filho usado pelos dois modos
#include <windows.h>
#include <unknwn.h>

#include <cstdio>
#include <string>

static const GUID kIID_IDirectInput8W = {0xBF798031, 0x483A, 0x4DA2, {0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00}};

static std::string ReadAll(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    std::string s(1 << 20, '\0');
    DWORD n = 0;
    ReadFile(h, &s[0], static_cast<DWORD>(s.size()), &n, nullptr);
    CloseHandle(h);
    s.resize(n);
    return s;
}

static int Fail(const char* msg) {
    std::printf("FALHOU: %s\n", msg);
    return 1;
}

static int Child(const std::wstring& dir) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);  // sem janela do Windows Error Reporting
    HMODULE h = LoadLibraryW((dir + L"\\dinput8.dll").c_str());
    if (!h) return 10;
    typedef HRESULT(WINAPI * Create)(HINSTANCE, DWORD, REFIID, void**, void*);
    auto create = reinterpret_cast<Create>(GetProcAddress(h, "DirectInput8Create"));
    if (!create) return 11;
    if (!GetProcAddress(h, "GetdfDIJoystick")) return 12;
    IUnknown* di = nullptr;
    HRESULT hr = create(GetModuleHandleW(nullptr), 0x0800, kIID_IDirectInput8W, reinterpret_cast<void**>(&di), nullptr);
    if (FAILED(hr) || !di) return 13;
    di->Release();
    Sleep(1600);  // deixa sair um relatorio de timing
    return 0;
}

static DWORD RunChild(const std::wstring& self, const std::wstring& dir) {
    std::wstring cmd = L"\"" + self + L"\" child \"" + dir + L"\"";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return 0xFFFFFFFF;
    WaitForSingleObject(pi.hProcess, 120000);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return code;
}

int wmain(int argc, wchar_t** argv) {
    if (argc >= 3 && std::wstring(argv[1]) == L"child") return Child(argv[2]);
    if (argc < 5) return Fail("uso: proxy_host load|crash <dll> <ini> <config>");
    std::wstring mode = argv[1], dll = argv[2], ini = argv[3], config = argv[4];

    wchar_t tmp[MAX_PATH], self[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring dir = std::wstring(tmp) + L"sr2fix_host_" + mode + L"_" + std::to_wstring(GetTickCount64());
    CreateDirectoryW(dir.c_str(), nullptr);
    if (!CopyFileW(dll.c_str(), (dir + L"\\dinput8.dll").c_str(), FALSE)) return Fail("copiar a dll");
    std::string iniText = ReadAll(ini);
    if (iniText.empty()) return Fail("ler o ini");

    if (mode == L"load") {  // liga a medicao do Marco 2 com relatorio a cada 1 s
        size_t m = iniText.find("Measure=0");
        if (m == std::string::npos) return Fail("Measure=0 nao esta no ini");
        iniText.replace(m, 9, "Measure=1");
        size_t r = iniText.find("ReportSeconds=10");
        if (r != std::string::npos) iniText.replace(r, 16, "ReportSeconds=1");
    }
    if (mode == L"crash") {
        if (config != L"Debug") { std::printf("PULADO: o crash de teste so existe no build Debug\n"); return 0; }
        size_t p = iniText.find("TestCrash=0");
        if (p == std::string::npos) return Fail("TestCrash=0 nao esta no ini");
        iniText.replace(p, 11, "TestCrash=1");
    }
    HANDLE f = CreateFileW((dir + L"\\sr2fix.ini").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD w = 0;
    WriteFile(f, iniText.data(), static_cast<DWORD>(iniText.size()), &w, nullptr);
    CloseHandle(f);

    DWORD code = RunChild(self, dir);
    std::string log = ReadAll(dir + L"\\sr2fix.log");
    std::printf("--- sr2fix.log ---\n%s------------------\n", log.c_str());

    if (mode == L"load") {
        if (code != 0) { std::printf("codigo de saida do filho: %lu\n", code); return Fail("o filho falhou"); }
        const char* expected[] = {"carregado (fase 1", "Fase 2 iniciada por DirectInput8Create", "SHA-256",
                                  "dinput8.dll do sistema carregado", "repassado -> 0x00000000", "Crash handler: ativo",
                                  "[Timing] Hooks de medicao em sr2_pc.exe", "[Timing] --- intervalo", "Sleep pedido",
                                  "Jogo encerrado (codigo 0)"};
        for (const char* e : expected)
            if (log.find(e) == std::string::npos) { std::printf("faltou no log: %s\n", e); return Fail("log incompleto"); }
        std::printf("OK: proxy carregou, repassou DirectInput8Create e registrou o ambiente\n");
        return 0;
    }
    // crash
    if (code != 0xC0000005) { std::printf("codigo de saida: 0x%08lX\n", code); return Fail("esperava 0xC0000005"); }
    if (log.find("CRASH (excecao nao tratada)") == std::string::npos) return Fail("crash nao registrado no log");
    if (log.find("Minidump salvo em") == std::string::npos) return Fail("minidump nao registrado");
    WIN32_FIND_DATAW fd;
    HANDLE fh = FindFirstFileW((dir + L"\\crashes\\SR2_*.dmp").c_str(), &fd);
    if (fh == INVALID_HANDLE_VALUE) return Fail("arquivo .dmp nao encontrado");
    FindClose(fh);
    if (fd.nFileSizeLow < 1024) return Fail(".dmp vazio");
    std::printf("OK: crash registrado e minidump de %lu KB gravado\n", fd.nFileSizeLow / 1024);
    return 0;
}
