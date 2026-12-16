# SR2Fix

[English](README.md) | **Português (Brasil)**

Um fix para a versão de PC do Saints Row 2 (`SR2_pc.exe`, 32 bits, DirectX 9), escrito do zero em C++. Ele funciona como uma `dinput8.dll` proxy: todas as correções são aplicadas na memória, com o jogo rodando. Nenhum arquivo do jogo é modificado, e o DRM da Steam fica intacto.

> Projeto em andamento. Foi testado em um único PC, então pode haver problemas em outros. O painel dentro do jogo e o log estão só em português por enquanto.

## O que ele faz

- **Tempo e ritmo dos quadros:** limitador de FPS próprio com frame time constante, correção do bug de relógio que acelera o jogo em alguns PCs e remoção das pausas que o jogo faz depois de cada quadro.
- **Estabilidade:** corrige um vazamento de handles e um crash na mistura de animações, e grava um log e um minidump quando o jogo cai.
- **Carregamento:** pré-carrega os pacotes do jogo no cache de arquivos do Windows e pode pular os vídeos de logo.
- **Janela:** janela sem bordas, Alt+Tab estável e a resolução do seu monitor no menu de vídeo.
- **Imagem:** sombras mais nítidas e de borda suave, oclusão ambiente em resolução cheia, filtro anisotrópico, fontes nítidas no HUD, distância de desenho maior, gradação de cor opcional e ajuste de bloom, blur e faixas das cutscenes.
- **Câmera:** presets a pé, campo de visão, câmera de carro alternativa e controle da centralização automática e do giro no freio de mão.
- **Controle:** ícones dos botões do Xbox, com troca automática para o teclado, e atalhos.
- **Painel no jogo:** F4, ou Back + D-pad para baixo, muda as opções enquanto você joga.

Cada recurso tem a sua chave no `sr2fix.ini`. A lista completa está no [registro de mudanças](CHANGELOG.pt-BR.md), e o funcionamento de cada um está nas [notas técnicas](docs/tecnico.pt-BR.md).

## Compatibilidade

| Executável | Situação |
|---|---|
| GOG | Onde a maior parte dos testes é feita. O jogo pode usar 4 GB de memória. |
| Steam | Mesma compilação do jogo. Limitado a 2 GB, então as opções em `Auto` escolhem valores mais leves. As opções mais novas não foram testadas de novo nele. |

Mantenha o jogo em 60 FPS: a física dele se comporta mal acima disso.

## Compilar

É preciso ter o Visual Studio 2022 (ou o Build Tools dele) com o conjunto de ferramentas C++, o CMake e o Windows SDK.

```powershell
cmake --preset x86
cmake --build --preset release
ctest --preset release
```

Os testes rodam numa pasta temporária e nunca tocam na pasta do jogo.

## Instalar

Feche o jogo e rode, na pasta do projeto:

```powershell
.\tools\install.ps1
```

O script acha a instalação da Steam sozinho. Para outra cópia, use `-GamePath "C:\caminho\Saints Row 2"`. Um `sr2fix.ini` que já exista é mantido. O script se recusa a rodar se a pasta já tiver uma `dinput8.dll` de outra origem.

As fontes nítidas do HUD precisam do Python com `numpy` e `Pillow`. Sem eles, o jogo usa as fontes originais.

### Arquivos opcionais

Estes scripts leem os pacotes da sua própria cópia do jogo e gravam cópias editadas em `sr2fix_files`. Os pacotes originais nunca são alterados.

| Script | O que gera |
|---|---|
| `python tools\font_hd.py <pasta do jogo>` | Fontes nítidas do HUD (o instalador já roda) |
| `python tools\lod_files.py <pasta do jogo>` | Distância maior para carros e árvores, neblina mais leve, pôr do sol roxo |
| `python tools\button_icons.py <pasta do jogo>` | Ícones corretos dos botões A e X |
| `python tools\night_files.py <pasta do jogo>` | Tabelas da noite, usadas com `[Night] Tables=1` |

## O que muda na pasta do jogo

São só arquivos novos:

- `dinput8.dll` e `sr2fix.ini`
- `sr2fix.ini.bak`, a cópia das suas configurações feita pelo painel
- `sr2fix.log`, `sr2fix.prev.log` e a pasta `crashes`
- `sr2fix_files`, com os arquivos gerados listados acima
- `sr2fix_memtrack.csv`, só se você ligar o medidor de memória

## Desinstalar

```powershell
.\tools\uninstall.ps1        # remove a DLL e o sr2fix.ini
.\tools\uninstall.ps1 -All   # remove também os logs e a pasta crashes
```

Depois, apague `sr2fix_files` e `sr2fix.ini.bak` à mão, se existirem. Se você escolheu uma resolução que só o fix coloca no menu, troque por outra antes de desinstalar.

Para desligar um recurso só, volte a opção dele ao valor original no `sr2fix.ini`. Os comentários do arquivo dizem qual é.

## Aviso legal

Este é um projeto de fã, não oficial, sem vínculo com os donos de Saints Row nem aprovação deles. Ele não contém arquivos do jogo, e você precisa ter a sua própria cópia. Ainda não há uma licença escolhida, então, por enquanto, todos os direitos são reservados.
