#include "fixes/loose_files.h"

#include <windows.h>

#include <intrin.h>

#include <cstring>
#include <map>
#include <vector>
#include <algorithm>
#include <cwctype>
#include <string>

#include "core/log.h"
#include "core/patch.h"
#include "hooks/caller.h"
#include "fixes/loose_rules.h"
#include "hooks/iat.h"
#include "util/sysinfo.h"

namespace sr2fix {
namespace loose_files {
namespace {

bool g_enabled = false;
std::wstring g_root;  // <jogo>\<folder>
std::vector<std::wstring> g_skip;  // subpastas (do primeiro nivel) ignoradas, em minusculas
std::vector<std::wstring> g_prio;  // subpastas (do primeiro nivel) que vencem quando o nome se repete
std::map<std::string, std::string> g_byPath;  // chave relativa -> caminho absoluto
std::map<std::string, std::string> g_byBase;  // so o nome -> caminho absoluto
std::map<std::string, bool> g_prioBase;       // so o nome -> veio de uma subpasta prioritaria
volatile LONG g_hits = 0;

typedef HANDLE(WINAPI* CreateFileAFn)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
CreateFileAFn o_CreateFileA = nullptr;
uintptr_t g_diskProbe = 0;  // funcao do jogo que acha um arquivo solto no disco (type 0)
void* g_lookupTramp = nullptr;

void Index(const std::wstring& dir, const std::string& rel, bool prio) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.cFileName[0] == L'.') continue;
        std::string name = Narrow(fd.cFileName);
        std::string r = rel.empty() ? name : rel + "\\" + name;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            std::wstring low = fd.cFileName;
            for (auto& c : low) c = static_cast<wchar_t>(towlower(c));
            if (rel.empty() && std::find(g_skip.begin(), g_skip.end(), low) != g_skip.end()) {
                LOG_I("[Arquivos] Subpasta %s desligada pelo ini; ignorada", name.c_str());
                continue;
            }
            bool p = prio || (rel.empty() && std::find(g_prio.begin(), g_prio.end(), low) != g_prio.end());
            Index(dir + L"\\" + fd.cFileName, r, p);
            continue;
        }
        std::string k = loose_rules::Key(r.c_str());
        std::string full = Narrow(dir + L"\\" + fd.cFileName);
        g_byPath[k] = full;
        std::string b = loose_rules::BaseName(k);
        auto it = g_byBase.find(b);
        if (it == g_byBase.end()) {
            g_byBase[b] = full;
            g_prioBase[b] = prio;
        } else if (prio && !g_prioBase[b]) {
            LOG_I("[Arquivos] %s: vale %s (no lugar de %s)", b.c_str(), full.c_str(), it->second.c_str());
            it->second = full;
            g_prioBase[b] = true;
        } else if (!prio && g_prioBase[b]) {
            LOG_I("[Arquivos] %s: vale %s (no lugar de %s)", b.c_str(), it->second.c_str(), full.c_str());
        } else {
            LOG_W("[Arquivos] Dois arquivos com o nome %s na pasta; vale %s", b.c_str(), it->second.c_str());
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

const std::string* Find(const char* name) {
    std::string k = loose_rules::Key(name);
    if (k.empty()) return nullptr;
    auto it = g_byPath.find(k);
    if (it != g_byPath.end()) return &it->second;
    if (k.find('\\') == std::string::npos) {
        it = g_byBase.find(k);
        if (it != g_byBase.end()) return &it->second;
    }
    return nullptr;
}

void Note(const char* name, const std::string& to) {
    LONG n = InterlockedIncrement(&g_hits);
    if (n <= 30 || n % 200 == 0) LOG_I("[Arquivos] %s -> %s (vez %ld)", name, to.c_str(), n);
}

HANDLE WINAPI H_CreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags,
                            HANDLE tmpl) {
    OuterCaller oc(_ReturnAddress());
    if (disp == OPEN_EXISTING && !(access & (GENERIC_WRITE | GENERIC_ALL))) {
        if (const std::string* to = Find(name)) {
            Note(name, *to);
            return o_CreateFileA(to->c_str(), access, share, sa, disp, flags, tmpl);
        }
    }
    return o_CreateFileA(name, access, share, sa, disp, flags, tmpl);
}

extern "C" int __cdecl LooseHas(const char* name) { return Find(name) ? 1 : 0; }

// Desvio na busca de arquivo do jogo (eax = registro de resultado, [esp+4] = nome). Se o nome esta na pasta,
// usa a busca de disco do proprio jogo (a abertura passa pelo CreateFileA acima e vai para a pasta);
// senao, ou se falhar, segue a busca normal (pacotes .vpp_pc).
__declspec(naked) void H_Lookup() {
    __asm {
        push eax
        push ecx
        push edx
        push dword ptr [esp + 16]
        call LooseHas
        add esp, 4
        test eax, eax
        pop edx
        pop ecx
        pop eax
        jz normal
        push eax
        push edi
        mov edi, eax
        mov dword ptr [edi + 0x108], 0
        mov dword ptr [edi + 0x10C], 0
        push 0
        push dword ptr [esp + 16]
        call dword ptr [g_diskProbe]
        add esp, 8
        pop edi
        cmp al, 1
        jne failed
        add esp, 4
        ret
    failed:
        pop eax
    normal:
        jmp dword ptr [g_lookupTramp]
    }
}

uintptr_t ScanExe(const uint8_t* pat, const char* mask, int* hits) {
    HMODULE exe = GetModuleHandleW(nullptr);
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exe);
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const uint8_t*>(exe) + dos->e_lfanew);
    uintptr_t start = reinterpret_cast<uintptr_t>(exe), end = start + nt->OptionalHeader.SizeOfImage;
    size_t n = std::strlen(mask);
    uintptr_t found = 0;
    *hits = 0;
    MEMORY_BASIC_INFORMATION mbi;
    for (uintptr_t p = start; p < end && VirtualQuery(reinterpret_cast<void*>(p), &mbi, sizeof(mbi));
         p = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize) {
        if (mbi.State != MEM_COMMIT || !(mbi.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE))) continue;
        const uint8_t* b = static_cast<const uint8_t*>(mbi.BaseAddress);
        size_t size = mbi.RegionSize;
        for (size_t i = 0; i + n <= size; ++i)
            if (loose_rules::MatchAt(b + i, pat, mask, n)) {
                found = reinterpret_cast<uintptr_t>(b + i);
                ++*hits;
            }
    }
    return found;
}

// Busca de arquivo: zera o registro e percorre a lista de lugares (disco, pacotes).
const uint8_t kLookup[] = {0x83, 0xEC, 0x08, 0x53, 0x8B, 0x5C, 0x24, 0x10, 0x55, 0x56, 0x8B, 0xF0, 0x33, 0xC0,
                           0x39, 0x05, 0, 0, 0, 0, 0x57, 0xC7, 0x06, 0xFF, 0xFF, 0xFF, 0xFF, 0xC7, 0x46, 0x04,
                           0xFF, 0xFF, 0xFF, 0xFF, 0xC6, 0x46, 0x08, 0x00};
const char kLookupMask[] = "xxxxxxxxxxxxxxxx????xxxxxxxxxxxxxxxxxx";
// Busca no disco: "cmp [esp+8],0 / push ebp / mov ebp,[esp+8] / push esi / jne / push 'rb'".
const uint8_t kDisk[] = {0x83, 0x7C, 0x24, 0x08, 0x00, 0x55, 0x8B, 0x6C, 0x24, 0x08, 0x56, 0x75, 0x70, 0x68};
const char kDiskMask[] = "xxxxxxxxxxxxxx";

bool InstallLookup() {
    int hits = 0;
    uintptr_t fn = ScanExe(kLookup, kLookupMask, &hits);
    if (hits != 1) {
        LOG_W("[Arquivos] Busca de arquivo do jogo achada %d vezes (esperado 1)", hits);
        return false;
    }
    g_diskProbe = ScanExe(kDisk, kDiskMask, &hits);
    if (hits != 1) {
        LOG_W("[Arquivos] Busca no disco achada %d vezes (esperado 1)", hits);
        return false;
    }
    // Primeiros 8 bytes: "sub esp,8 / push ebx / mov ebx,[esp+10h]", sem endereco relativo.
    void* tramp = patch::Detour("Arquivos", "Busca de arquivo do jogo", fn, 8, reinterpret_cast<void*>(&H_Lookup));
    if (!tramp) return false;
    g_lookupTramp = tramp;
    LOG_I("[Arquivos] Busca de arquivo do jogo desviada em 0x%08X (disco 0x%08X)", static_cast<unsigned>(fn),
          static_cast<unsigned>(g_diskProbe));
    return true;
}

}  // namespace

void Configure(bool enabled, const std::wstring& gameDir, const std::string& folder,
               const std::vector<std::wstring>& skip, const std::vector<std::wstring>& priority) {
    g_enabled = enabled;
    g_skip = skip;
    g_prio = priority;
    g_root = gameDir + L"\\" + std::wstring(folder.begin(), folder.end());
}

void Start() {
    if (!g_enabled) return;
    Index(g_root, std::string(), false);
    if (g_byPath.empty()) {
        LOG_I("[Arquivos] Pasta %s vazia ou ausente; nada desviado", Narrow(g_root).c_str());
        return;
    }
    LOG_I("[Arquivos] %u arquivo(s) soltos em %s", static_cast<unsigned>(g_byPath.size()), Narrow(g_root).c_str());
    void* orig = nullptr;
    if (!HookIat(GetModuleHandleW(nullptr), "KERNEL32.dll", "CreateFileA", reinterpret_cast<void*>(&H_CreateFileA),
                 &orig) ||
        !orig || orig == reinterpret_cast<void*>(&H_CreateFileA)) {
        LOG_W("[Arquivos] CreateFileA do exe nao desviado; pasta ignorada");
        return;
    }
    o_CreateFileA = reinterpret_cast<CreateFileAFn>(orig);
    if (!InstallLookup()) LOG_W("[Arquivos] So arquivos soltos no disco serao trocados (nao os de dentro dos .vpp_pc)");
}

}  // namespace loose_files
}  // namespace sr2fix
