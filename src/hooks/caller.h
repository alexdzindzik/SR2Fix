#pragma once
// Endereco de retorno no codigo do jogo para hooks empilhados: o hook mais externo grava aqui antes de
// chamar o proximo, e o diagnostico usa este valor em vez do proprio _ReturnAddress (que seria o nosso hook).
namespace sr2fix {
extern thread_local void* t_gameCaller;

// Varios modulos desviam a mesma funcao do Windows (ex.: CreateFileA) e ficam em cadeia. So o primeiro da cadeia ve
// o endereco de retorno do jogo; os seguintes veriam o nosso proprio hook. Todo hook que repassa a chamada cria um
// OuterCaller com o seu _ReturnAddress(); quem precisa do endereco do jogo usa GameReturn(). (Sem isso, o fechamento
// dos eventos de arquivo parou de reconhecer a rotina do jogo quando a pasta de arquivos soltos entrou na cadeia.)
extern thread_local void* t_outerCaller;
struct OuterCaller {
    bool set;
    explicit OuterCaller(void* ret) : set(!t_outerCaller) {
        if (set) t_outerCaller = ret;
    }
    ~OuterCaller() {
        if (set) t_outerCaller = nullptr;
    }
    OuterCaller(const OuterCaller&) = delete;
    OuterCaller& operator=(const OuterCaller&) = delete;
};
inline void* GameReturn(void* ownRet) { return t_outerCaller ? t_outerCaller : ownRet; }
}
