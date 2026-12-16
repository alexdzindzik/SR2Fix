#pragma once
#include <d3d9.h>

namespace sr2fix {
namespace ssao {

struct Settings {
    bool enabled = true;
    float strength = 1.0f;   // 0..1: quanto da oclusao vai para a imagem
    float intensity = 2.0f;  // forca do escurecimento antes da mistura
    float radius = 1.0f;     // metros
    float maxDistance = 150.0f;
    int debug = 0;           // cena branca: sobra so a oclusao (para conferir)
};

// O jogo calcula um AO proprio em 512x384 e multiplica na cena antes da agua e do HUD. Aqui o mesmo ponto recebe
// um AO nosso em resolucao cheia, feito a partir da profundidade linear do proprio jogo.
void Configure(const Settings& s);
bool Reload(const Settings& s);
void OnDeviceCreated(IDirect3DDevice9* dev);
void OnReset();

}  // namespace ssao
}  // namespace sr2fix
