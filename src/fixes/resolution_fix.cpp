#include "fixes/resolution_fix.h"

#include <windows.h>

#include <vector>

#include "core/log.h"
#include "fixes/res_table.h"
#include "fixes/window_fix.h"
#include "util/sysinfo.h"

namespace sr2fix {
namespace resolution_fix {
namespace {

BOOL CALLBACK Collect(HMONITOR mon, HDC, LPRECT, LPARAM param) {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi))
        reinterpret_cast<std::vector<window_fix::MonitorDesc>*>(param)->push_back(
            {mi.szDevice, mi.rcMonitor, (mi.dwFlags & MONITORINFOF_PRIMARY) != 0});
    return TRUE;
}

// Resolucao real do monitor (EnumDisplaySettings nao sofre a virtualizacao de DPI do Windows).
bool MonitorResolution(int wanted, DWORD* w, DWORD* h, std::wstring* name) {
    std::vector<window_fix::MonitorDesc> mons;
    EnumDisplayMonitors(nullptr, nullptr, Collect, reinterpret_cast<LPARAM>(&mons));
    int idx = window_fix::PickMonitor(mons, wanted, -1);
    if (idx < 0) return false;
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (!EnumDisplaySettingsW(mons[idx].device.c_str(), ENUM_CURRENT_SETTINGS, &dm)) return false;
    *w = dm.dmPelsWidth;
    *h = dm.dmPelsHeight;
    *name = mons[idx].device;
    return true;
}

// Procura a tabela em todas as regioes legiveis da imagem do exe.
uint32_t* FindTable(int* hits) {
    HMODULE exe = GetModuleHandleW(nullptr);
    auto base = reinterpret_cast<uint8_t*>(exe);
    auto nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    uint8_t* end = base + nt->OptionalHeader.SizeOfImage;
    uint32_t* found = nullptr;
    *hits = 0;
    for (uint8_t* p = base; p < end;) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(p, &mbi, sizeof(mbi))) break;
        uint8_t* regionEnd = static_cast<uint8_t*>(mbi.BaseAddress) + mbi.RegionSize;
        if (regionEnd > end) regionEnd = end;
        const DWORD readable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ |
                               PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
        if (mbi.State == MEM_COMMIT && (mbi.Protect & readable) && !(mbi.Protect & PAGE_GUARD)) {
            size_t off = 0;
            int n = res_table::Find(p, static_cast<size_t>(regionEnd - p), &off);
            if (n > 0 && !found) found = reinterpret_cast<uint32_t*>(p + off);
            *hits += n;
        }
        p = regionEnd;
    }
    return found;
}

DWORD g_newW = 0, g_newH = 0;

// Memoria onde o jogo guarda os textos: privada RW (heap e pools do jogo) e a .data do exe.
bool Scannable(const MEMORY_BASIC_INFORMATION& m, HMODULE exe) {
    if (m.State != MEM_COMMIT || m.Protect != PAGE_READWRITE) return false;
    return m.Type == MEM_PRIVATE || (m.Type == MEM_IMAGE && m.AllocationBase == exe);
}

// Le em blocos via ReadProcessMemory (se o jogo liberar a memoria no meio, a leitura so falha, sem excecao)
// e escreve de volta so os bytes trocados.
int PatchRange(uint8_t* begin, uint8_t* end, const char* label, std::vector<uint8_t>& buf, std::vector<uint8_t>& copy,
               size_t* bytes) {
    HANDLE self = GetCurrentProcess();
    const size_t overlap = 32;
    int total = 0;
    for (uint8_t* q = begin; q < end;) {
        size_t want = static_cast<size_t>(end - q);
        if (want > buf.size()) want = buf.size();
        SIZE_T got = 0;
        if (!ReadProcessMemory(self, q, buf.data(), want, &got) || got <= overlap) break;
        copy.assign(buf.begin(), buf.begin() + got);
        int n = res_table::ReplaceLabel(buf.data(), got, label);
        for (size_t i = 0; n > 0 && i < got; ++i) {
            if (buf[i] == copy[i]) continue;
            size_t j = i;
            while (j < got && buf[j] != copy[j]) ++j;
            SIZE_T wrote = 0;
            WriteProcessMemory(self, q + i, buf.data() + i, j - i, &wrote);
            i = j;
        }
        total += n;
        *bytes += got;
        if (q + got >= end) break;
        q += got - overlap;
    }
    return total;
}

struct Range { uint8_t* begin; uint8_t* end; };

// A tabela muda a resolucao, mas o texto "2048x1536" do menu e fixo. Esta thread troca o texto na memoria. So funciona com
// o mesmo numero de letras, porque nao ha espaco para mais.
DWORD WINAPI LabelThread(LPVOID) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
    char label[32];
    wsprintfA(label, "%lux%lu", g_newW, g_newH);
    if (lstrlenA(label) != static_cast<int>(sizeof(res_table::kOldLabel) - 1)) {
        LOG_W("[Resolution] Rotulo \"%s\" nao tem 9 caracteres; no menu a entrada continua escrita \"2048x1536\"",
              label);
        return 0;
    }
    HMODULE exe = GetModuleHandleW(nullptr);
    std::vector<uint8_t> buf(1 << 20), copy;
    std::vector<Range> hot;  // alocacoes onde o texto ja apareceu (pool da interface): varridas a cada 2 s
    int total = 0;
    // O jogo recria os textos quando recarrega a interface (ao carregar um save), entao a busca continua a
    // sessao toda: rapida nas alocacoes conhecidas e completa a cada ~30 s, na prioridade mais baixa.
    for (unsigned tick = 0;; ++tick) {
        Sleep(2000);
        bool full = tick % (hot.empty() ? 5u : 15u) == 0;  // completa a cada 10 s ate achar, depois a cada 30 s
        size_t bytes = 0;
        int n = 0;
        DWORD t0 = GetTickCount();
        if (full) {
            for (uint8_t* p = reinterpret_cast<uint8_t*>(0x10000); p < reinterpret_cast<uint8_t*>(0x7FFF0000);) {
                MEMORY_BASIC_INFORMATION mbi{};
                if (!VirtualQuery(p, &mbi, sizeof(mbi))) break;
                uint8_t* rb = static_cast<uint8_t*>(mbi.BaseAddress);
                uint8_t* re = rb + mbi.RegionSize;
                if (Scannable(mbi, exe)) {
                    int k = PatchRange(rb, re, label, buf, copy, &bytes);
                    if (k > 0) {
                        bool known = false;
                        for (const Range& r : hot) known = known || (r.begin == rb);
                        if (!known && hot.size() < 16) hot.push_back({rb, re});
                    }
                    n += k;
                }
                p = re;
            }
        } else {
            for (const Range& r : hot) {
                MEMORY_BASIC_INFORMATION mbi{};
                if (VirtualQuery(r.begin, &mbi, sizeof(mbi)) && Scannable(mbi, exe))
                    n += PatchRange(r.begin, r.end, label, buf, copy, &bytes);
            }
        }
        if (n > 0) {
            total += n;
            LOG_I("[Resolution] Texto do menu \"2048x1536\" trocado por \"%s\" em %d lugar(es) (total %d)", label, n,
                  total);
        }
        if (full)
            LOG_D("[Resolution] Busca completa do texto do menu: %u MB em %lu ms, %u areas quentes",
                  static_cast<unsigned>(bytes >> 20), GetTickCount() - t0, static_cast<unsigned>(hot.size()));
    }
}

}  // namespace

void StartLabelFix() {
    if (!g_newW) return;
    HANDLE t = CreateThread(nullptr, 0, LabelThread, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
}

bool Apply(int monitor, int width, int height) {
    DWORD w = static_cast<DWORD>(width), h = static_cast<DWORD>(height);
    std::wstring name = L"(ini)";
    if (w == 0 || h == 0) {
        if (!MonitorResolution(monitor, &w, &h, &name)) {
            LOG_W("[Resolution] Nao consegui ler a resolucao do monitor; lista do menu nao alterada");
            return false;
        }
    }
    int hits = 0;
    uint32_t* table = FindTable(&hits);
    if (hits != 1) {
        LOG_W("[Resolution] Tabela de resolucoes do menu encontrada %d vezes (esperado 1); nada alterado", hits);
        return false;
    }
    uint32_t* widths = table;
    uint32_t* heights = table + res_table::kCount;
    int slot = res_table::SlotFor(widths, heights, w, h);
    if (slot < 0) {
        LOG_I("[Resolution] %lux%lu ja esta na lista do menu (tabela em 0x%p)", w, h, table);
        return true;
    }
    DWORD old = 0;
    if (!VirtualProtect(table, res_table::kCount * 8, PAGE_READWRITE, &old)) {
        LOG_W("[Resolution] VirtualProtect falhou (%lu); lista do menu nao alterada", GetLastError());
        return false;
    }
    uint32_t prevW = widths[slot], prevH = heights[slot];
    widths[slot] = w;
    heights[slot] = h;
    VirtualProtect(table, res_table::kCount * 8, old, &old);
    g_newW = w;
    g_newH = h;
    LOG_I("[Resolution] Lista do menu de video: %ux%u trocada por %lux%lu (%s), tabela em 0x%p", prevW, prevH, w, h,
          Narrow(name).c_str(), table);
    return true;
}

}  // namespace resolution_fix
}  // namespace sr2fix
