#include "fixes/preload.h"

#include <windows.h>

#include <algorithm>
#include <string>
#include <vector>

#include "core/log.h"
#include "hooks/iat.h"

namespace sr2fix {
namespace preload {
namespace {

bool g_enabled = false;
std::wstring g_dir;
int g_minFreeGb = 8;

// O jogo le do disco pelo ReadFile do exe/DFEngine.dll; nossa leitura usa o kernel32 direto, entao todo ReadFile
// que passa aqui e do jogo. Enquanto o jogo le, o pre-carregamento espera (num disco lento os dois brigam).
typedef BOOL(WINAPI* ReadFileFn)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
ReadFileFn o_ReadFile = nullptr;
volatile LONG g_lastGameRead = 0;  // GetTickCount da ultima leitura do jogo
volatile LONG g_running = 0;
bool g_hooked = false;
const DWORD kQuietMs = 150;        // espera o jogo ficar esse tempo sem ler

// Marca a hora em que o jogo leu do disco, para o pre-carregamento ceder a vez.
BOOL WINAPI H_ReadFile(HANDLE f, LPVOID buf, DWORD n, LPDWORD read, LPOVERLAPPED ov) {
    if (g_running) InterlockedExchange(&g_lastGameRead, static_cast<LONG>(GetTickCount()));
    return o_ReadFile(f, buf, n, read, ov);
}

// Espera o jogo parar de ler; devolve os ms esperados.
DWORD YieldToGame() {
    DWORD waited = 0;
    while (GetTickCount() - static_cast<DWORD>(g_lastGameRead) < kQuietMs && waited < 10000) {
        Sleep(20);
        waited += 20;
    }
    return waited;
}

// Ordem: o que o jogo le andando pela cidade primeiro; musica por ultimo.
int Rank(const std::wstring& name) {
    static const wchar_t* order[] = {L"patch", L"common", L"chunks", L"meshes", L"textures", L"anims",
                                     L"pegs",  L"cutscenes", L"audio", L"music"};
    std::wstring n = name;
    std::transform(n.begin(), n.end(), n.begin(), ::towlower);
    for (int i = 0; i < static_cast<int>(sizeof(order) / sizeof(order[0])); ++i)
        if (n.compare(0, wcslen(order[i]), order[i]) == 0) return i;
    return 50;
}

struct File {
    std::wstring name;
    ULONGLONG size;
};

// Le todos os pacotes uma vez, em pedacos pequenos, so para deixa-los no cache do Windows. O conteudo e descartado.
DWORD WINAPI Run(void*) {
    // Prioridade de disco e CPU baixa: o jogo sempre passa na frente.
    // Sem o modo BACKGROUND: ele marca as paginas lidas com prioridade de memoria baixa, e com a RAM cheia o
    // Windows descarta esse cache primeiro (medido em 11/12: pacotes frios de novo a cada sessao). So prioridade
    // de CPU baixa; a disputa de disco ja e resolvida cedendo a vez as leituras do jogo.
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
    std::vector<File> files;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW((g_dir + L"\\*.vpp_pc").c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            files.push_back({fd.cFileName, (static_cast<ULONGLONG>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow});
    } while (FindNextFileW(f, &fd));
    FindClose(f);
    std::stable_sort(files.begin(), files.end(), [](const File& a, const File& b) { return Rank(a.name) < Rank(b.name); });
    ULONGLONG total = 0;
    for (auto& x : files) total += x.size;

    MEMORYSTATUSEX ms = {sizeof(ms)};
    GlobalMemoryStatusEx(&ms);
    const double gb = 1024.0 * 1024 * 1024;
    if (ms.ullAvailPhys < total * 2 + static_cast<ULONGLONG>(g_minFreeGb) * 1024 * 1024 * 1024) {
        LOG_W("[Preload] RAM livre %.1f GB; precisa de %.1f GB (2x os %.1f GB dos pacotes + %d GB): nao vou pre-carregar",
              ms.ullAvailPhys / gb, (total * 2) / gb + g_minFreeGb, total / gb, g_minFreeGb);
        return 0;
    }
    LOG_I("[Preload] Lendo %zu pacotes (%.1f GB) para o cache do Windows; RAM livre %.1f de %.1f GB", files.size(),
          total / gb, ms.ullAvailPhys / gb, ms.ullTotalPhys / gb);

    const DWORD kBuf = 256 << 10;  // pedacos pequenos: o jogo nunca espera mais que um
    void* buf = VirtualAlloc(nullptr, kBuf, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!buf) return 0;
    LARGE_INTEGER freq, t0, t1, ta, tb;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    ULONGLONG done = 0;
    ULONGLONG yieldedMs = 0;
    InterlockedExchange(&g_running, 1);
    for (auto& x : files) {
        HANDLE h = CreateFileW((g_dir + L"\\" + x.name).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, 0, nullptr);  // sem SEQUENTIAL_SCAN: ver io_fix (prioridade do cache)
        if (h == INVALID_HANDLE_VALUE) continue;
        QueryPerformanceCounter(&ta);
        ULONGLONG got = 0;
        DWORD r = 0;
        for (;;) {
            if (g_hooked) yieldedMs += YieldToGame();
            if (!ReadFile(h, buf, kBuf, &r, nullptr) || !r) break;
            got += r;
        }
        CloseHandle(h);
        QueryPerformanceCounter(&tb);
        double s = static_cast<double>(tb.QuadPart - ta.QuadPart) / freq.QuadPart;
        done += got;
        LOG_I("[Preload] %ls: %.0f MB em %.1f s (%.0f MB/s)", x.name.c_str(), got / 1048576.0, s,
              s > 0 ? got / 1048576.0 / s : 0.0);
    }
    InterlockedExchange(&g_running, 0);
    QueryPerformanceCounter(&t1);
    VirtualFree(buf, 0, MEM_RELEASE);
    double s = static_cast<double>(t1.QuadPart - t0.QuadPart) / freq.QuadPart;
    LOG_I("[Preload] Pronto: %.1f GB em %.0f s (%.0f MB/s); %.1f s esperando o jogo ler. Pacotes rapidos (>2 GB/s) ja "
          "estavam no cache.", done / gb, s, s > 0 ? done / 1048576.0 / s : 0.0, yieldedMs / 1000.0);
    return 0;
}

}  // namespace

void Configure(bool enabled, const std::wstring& gameDir, int minFreeGb) {
    g_enabled = enabled;
    g_dir = gameDir;
    g_minFreeGb = minFreeGb;
}

void Start() {
    if (!g_enabled) return;
    // Original definido antes do desvio: o jogo pode chamar ReadFile no instante em que o IAT muda.
    o_ReadFile = reinterpret_cast<ReadFileFn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "ReadFile"));
    HMODULE mods[] = {GetModuleHandleW(nullptr), GetModuleHandleW(L"DFEngine.dll")};
    for (HMODULE m : mods) {
        void* orig = nullptr;
        if (o_ReadFile && m && HookIat(m, "KERNEL32.dll", "ReadFile", reinterpret_cast<void*>(&H_ReadFile), &orig))
            g_hooked = true;
    }
    if (!g_hooked) LOG_W("[Preload] ReadFile do jogo nao desviado; vou ler sem dar passagem ao jogo");
    HANDLE t = CreateThread(nullptr, 0, Run, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
}

}  // namespace preload
}  // namespace sr2fix
