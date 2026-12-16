#pragma once
#include <string>
#include <vector>

namespace sr2fix {
namespace loose_files {

// Pasta de arquivos soltos: um arquivo em <jogo>\<folder> substitui o arquivo de mesmo nome que o jogo carregaria,
// seja solto no disco ou dentro de um .vpp_pc. Os originais nao sao tocados; apagar a pasta desfaz tudo.
// skip: subpastas do primeiro nivel a ignorar (minusculas), ex. "lod" quando [Draw] Tables=0.
// priority: subpastas do primeiro nivel que vencem quando o mesmo nome aparece em outra, ex. "noite" (que ja leva
// as mudancas de "lod" junto).
void Configure(bool enabled, const std::wstring& gameDir, const std::string& folder,
               const std::vector<std::wstring>& skip, const std::vector<std::wstring>& priority = {});
// Fase 2: indexa a pasta e instala os desvios (so se houver arquivos).
void Start();

}  // namespace loose_files
}  // namespace sr2fix
