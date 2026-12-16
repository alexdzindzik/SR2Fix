// Nucleo unico de patch em memoria. Toda alteracao no codigo do jogo passa por aqui:
//  1. o endereco vem de uma assinatura (AOB) que precisa aparecer exatamente 1 vez no exe carregado;
//  2. os bytes originais sao guardados antes da escrita;
//  3. cada patch fica registrado (dono, nome, endereco, bytes antes/depois) e aparece no log;
//  4. Restore devolve os bytes originais (so se ninguem mais mexeu neles depois).
// Nada aqui grava no arquivo do executavel.
#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>

namespace sr2fix {
namespace patch {

// Procura o padrao nas paginas executaveis do exe do jogo. Devolve o endereco se houver exatamente 1 ocorrencia;
// senao 0 (e *hits diz quantas). owner/name so para a mensagem do log. missingOk: 0 ocorrencias nao gera aviso (codigo que
// so existe em um dos executaveis, como o laco de atraso da GOG).
uintptr_t FindUnique(const char* owner, const char* name, const uint8_t* pat, const char* mask, size_t len, int* hits = nullptr,
                     bool missingOk = false);

// Escreve n bytes em addr. Guarda os originais, registra e loga. Recusa se o intervalo ja tem patch registrado.
// n <= kMaxBytes. Devolve false (sem alterar nada) em qualquer falha.
constexpr size_t kMaxBytes = 16;
bool Write(const char* owner, const char* name, uintptr_t addr, const void* bytes, size_t n);

// Desvia o inicio de uma funcao do jogo para hook: copia os len primeiros bytes (instrucoes inteiras, SEM endereco
// relativo; 5 <= len <= kMaxBytes) para um trampolim que termina em "jmp fn+len", e escreve "jmp hook" + nops em fn
// pelo Write acima. *orig recebe o trampolim (chamar para executar a funcao original) ANTES do desvio existir: outra
// thread do jogo pode entrar no hook assim que o jmp e escrito. Em falha devolve false, com *orig nulo e nada alterado.
bool Detour(const char* owner, const char* name, uintptr_t fn, size_t len, void* hook, void* volatile* orig);

// Devolve os bytes originais do patch (owner, name). So restaura se a memoria ainda tem os bytes que escrevemos.
bool Restore(const char* owner, const char* name);

int Count();
// Resumo no log: quantos patches, de quais modulos.
void LogSummary();

}  // namespace patch
}  // namespace sr2fix
