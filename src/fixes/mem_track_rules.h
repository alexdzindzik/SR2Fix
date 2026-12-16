#pragma once
// MemTrack: logica pura (testada em unit_tests). Tabela de pools sem lock e formatacao das linhas do CSV.
#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace sr2fix {
namespace mem_track_rules {

// "6A FF 68 ?? ..." -> bytes + mascara ('x' confere, '?' coringa). Devolve o tamanho ou 0 se o texto for invalido
// ou nao couber em cap. mask recebe cap+1 caracteres no maximo (termina em zero).
inline size_t ParseAob(const char* text, uint8_t* pat, char* mask, size_t cap) {
    size_t n = 0;
    auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return -1;
    };
    const char* p = text;
    while (*p) {
        if (*p == ' ') {
            ++p;
            continue;
        }
        if (!p[1] || (p[2] && p[2] != ' ')) return 0;
        if (n >= cap) return 0;
        if (p[0] == '?' && p[1] == '?') {
            pat[n] = 0;
            mask[n] = '?';
        } else {
            int hi = hex(p[0]), lo = hex(p[1]);
            if (hi < 0 || lo < 0) return 0;
            pat[n] = static_cast<uint8_t>(hi * 16 + lo);
            mask[n] = 'x';
        }
        ++n;
        p += 2;
    }
    mask[n] = 0;
    return n;
}

enum Kind : uint8_t { kUnknown = 0, kVirtual = 1, kStatic = 2 };

// Contadores de um pool. So operacoes Interlocked: os hooks rodam nas threads do jogo, sem lock.
struct PoolStat {
    void* volatile key;           // endereco do objeto de pool (nullptr = vago)
    volatile LONG kind;           // Kind
    volatile LONG liveAllocs;     // pools virtuais: allocs desde que o uso voltou a zero (rollback)
    volatile LONG allocs;         // allocs com sucesso desde o registro
    volatile LONG fails;          // allocs que devolveram 0
    volatile LONG64 bytes;        // bytes pedidos com sucesso desde o registro
    volatile LONG inits;          // quantas vezes o init (reserva) rodou neste objeto
    volatile LONG createdMs;      // ms desde a carga da DLL no ultimo init (-1 = antes de existir o hook)
    volatile LONG late;           // 1 = criado depois da carga inicial
    volatile LONG vtable;         // vtable do objeto quando foi registrado (outra = objeto destruido/reusado)
};

// Indice inicial para o endereco (hash multiplicativo). mask = slots - 1 (potencia de 2).
inline uint32_t SlotFor(const void* p, uint32_t mask) {
    uint32_t v = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p)) >> 2;
    return (v * 2654435761u) & mask;
}

// Tabela de enderecamento aberto, sem remocao. Insercao por compare-exchange; leitura sem lock.
// Devolve o slot do endereco (cria se faltar) ou nullptr se a tabela estiver cheia ate maxProbe.
inline PoolStat* FindOrAdd(PoolStat* table, uint32_t slots, void* key, bool create, bool* added = nullptr,
                           uint32_t maxProbe = 64) {
    if (added) *added = false;
    if (!key) return nullptr;
    uint32_t mask = slots - 1, i = SlotFor(key, mask);
    for (uint32_t probe = 0; probe < maxProbe && probe < slots; ++probe, i = (i + 1) & mask) {
        void* k = table[i].key;
        if (k == key) return &table[i];
        if (k) continue;
        if (!create) return nullptr;
        void* prev = InterlockedCompareExchangePointer(const_cast<void**>(&table[i].key), key, nullptr);
        if (prev == nullptr) {
            if (added) *added = true;
            return &table[i];
        }
        if (prev == key) return &table[i];  // outra thread inseriu o mesmo agora
    }
    return nullptr;
}

// Carga inicial terminada? loadEndMs = 0 enquanto a fase 2 nao comecou.
inline bool IsLate(uint32_t nowMs, uint32_t loadEndMs) { return loadEndMs != 0 && nowMs >= loadEndMs; }

// Leitura de um pool no relatorio e coerente? O objeto pode ter sido destruido (pools na pilha, instancias de
// atividade) e a memoria reaproveitada: a vtable muda ou os campos deixam de fazer sentido.
inline bool PlausibleRow(uint32_t vtNow, uint32_t vtRegistered, bool nameOk, uint32_t reserved, uint32_t committed,
                         uint32_t used) {
    if (vtRegistered && vtNow != vtRegistered) return false;
    if (!nameOk) return false;
    return used <= reserved && committed <= reserved;
}

// Cabecalho e linhas do sr2fix_memtrack.csv (uma linha "proc" e uma "pool" por pool a cada intervalo).
inline const char* CsvHeader() {
    return "t_s,row,pool,addr,kind,reserved,committed,used,live_allocs,allocs,alloc_bytes,fails,late,"
           "va_commit,va_reserve,va_free,va_largest_free,private_bytes\n";
}

inline int CsvProcRow(char* out, size_t cap, uint32_t tSec, uint64_t vaCommit, uint64_t vaReserve, uint64_t vaFree,
                      uint64_t vaLargest, uint64_t priv) {
    return _snprintf_s(out, cap, _TRUNCATE, "%u,proc,,,,,,,,,,,,%llu,%llu,%llu,%llu,%llu\n", tSec,
                       static_cast<unsigned long long>(vaCommit), static_cast<unsigned long long>(vaReserve),
                       static_cast<unsigned long long>(vaFree), static_cast<unsigned long long>(vaLargest),
                       static_cast<unsigned long long>(priv));
}

// Nome entre aspas; aspas e virgulas do nome viram '_' (o nome vem da memoria do jogo).
inline int CsvPoolRow(char* out, size_t cap, uint32_t tSec, const char* name, uint32_t addr, int kind, uint32_t reserved,
                      uint32_t committed, uint32_t used, long liveAllocs, long allocs, long long bytes, long fails,
                      int late) {
    char safe[40];
    size_t i = 0;
    for (; name && name[i] && i + 1 < sizeof(safe); ++i) safe[i] = (name[i] == '"' || name[i] == ',') ? '_' : name[i];
    safe[i] = 0;
    const char* k = kind == kVirtual ? "virtual" : kind == kStatic ? "static" : "?";
    return _snprintf_s(out, cap, _TRUNCATE, "%u,pool,\"%s\",0x%08X,%s,%u,%u,%u,%ld,%ld,%lld,%ld,%d,,,,,\n", tSec, safe,
                       addr, k, reserved, committed, used, liveAllocs, allocs, bytes, fails, late);
}

}  // namespace mem_track_rules
}  // namespace sr2fix
