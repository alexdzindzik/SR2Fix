#pragma once

namespace sr2fix {
namespace lod_force {

// Detalhe maximo:
// - meshLod: todo objeto com varios modelos de detalhe (classe rl_lod_mesh_inst do jogo) usa sempre o modelo mais
//   detalhado, em vez de trocar pela distancia (a funcao do jogo que escolhe o modelo e desviada para uma copia nossa
//   que devolve 0 quando ligado). toggleKey alterna ao vivo para comparar.
// - shaderNight: a noite (19h-7h, gameplay_constants.xtbl Shader_LOD) o jogo baixa o detalhe dos shaders; com isso
//   ligado usa o mesmo nivel do dia (o mesmo que as cenas do jogo usam em "Shader LOD Force Highest").
// Tudo achado por padrao de bytes; sem achar, nada e alterado.
void Configure(bool meshLod, bool shaderNight, int toggleKey);
void Start();
void Reload(bool meshLod);

}  // namespace lod_force
}  // namespace sr2fix
