# Registro de mudanças do SR2Fix

[English](CHANGELOG.md) | **Português (Brasil)**

Atualizado a cada entrega. Datas no formato dia/mes/ano.
Todas as correcoes atuam so em memoria (proxy `dinput8.dll`); nada e gravado no executavel do jogo.
Detalhes tecnicos, chaves do ini e como desfazer cada item: ver `docs/tecnico.pt-BR.md`.

## 0.1.0 (16/12/2026)

Primeira versao publica. Reune o trabalho desde 06/12/2026.

### Base
- Proxy `dinput8.dll` com log, configuracao por `sr2fix.ini` e instalador/desinstalador com backup.
- Crash handler: codigo da excecao, endereco, modulo, pilha de chamadas e minidump.
- Ini recarregado com o jogo aberto (cores, camera, controle, prompts, sombras, FPS).
- Enderecos do jogo achados por assinatura de bytes (AOB) ou pelo nome da variavel; nenhum endereco fixo.
- Executaveis validados: Steam e GOG (mesma compilacao).
- Cada desvio guarda a funcao original antes de entrar em vigor, entao o jogo nunca passa por um ponteiro vazio.
- Os resumos da sessao vao para o log quando o jogo pede para fechar, e nao mais enquanto o Windows descarrega a DLL.

### Tempo e frame pacing
- Correcao do relogio: o jogo dividia a frequencia do contador por 1.000.000 com divisao inteira (bug de velocidade).
- Limitador de FPS proprio com timer de alta resolucao e frame pacing.
- Removida a pausa que o jogo faz depois de cada quadro (segurava perto de 35 FPS de folga).
- Removidas as duas pausas fixas de 30 ms por quadro do menu principal (menu preso em ~30 FPS).
- Exe da GOG: neutralizado o laco de atraso depois de cada quadro (106 -> 132 FPS no passeio de teste).
- FPS normal sem foco (o jogo caia para ~17 FPS em Alt+Tab).
- Espera fina da thread do jogo pela de render e das threads de trabalho pela fila.

### Estabilidade e carregamento
- Janela sem bordas e Alt+Tab estavel; resolucao nativa no menu de video.
- Fechamento dos eventos de arquivo que o jogo vazava (~1.700 handles abertos -> 237).
- Pacotes `.vpp_pc` abertos com o cache do Windows (o jogo pedia sem cache): pior travada de 500-880 ms -> 82 ms.
- Pre-carga dos pacotes na RAM ao abrir o jogo (6 s a partir da segunda abertura).
- Diagnostico de memoria, dos pools do jogo e de travadas (so leitura).
- Correcao de crash: `[Stability] AnimNaNGuard=1` (ligado por padrao). Quando o peso de uma animacao de personagem vira NaN, o jogo lia dados que nao tinha preparado e caia em `sr2_pc.exe+0x8E5199` (visto dirigindo a 120 FPS). Agora essa animacao e ignorada naquele quadro e o log avisa (no maximo 1 linha a cada 5 s, com a animacao e o FPS).
  16/12/2026: um 3o ponto da mesma funcao (peso por osso, 0xCEA123) tinha o mesmo teste e derrubou o jogo ao entrar
  no carro (`sr2_pc.exe+0x8E3FE2`, peso NaN no minidump). Ele tambem passou a ignorar NaN, na mesma chave, com
  contador proprio no log.
- `[Diagnostics] SimStats` (desligado por padrao, so leitura): mede o laco do jogo e o passo da fisica (Havok) a cada N segundos: quadros por segundo, dt do jogo, passos de fisica por quadro.
- `[Diagnostics] MemTrack` (desligado por padrao): medidor de memoria por pool. Conta reservas, allocs e bytes de
  cada pool do jogo, avisa quando um pool e criado depois da carga inicial e grava o espaco de 32 bits
  (reservado, commit, livre, maior bloco livre) e a memoria privada em `sr2fix.log` e `sr2fix_memtrack.csv`.
- Pular os videos de logo da abertura.

### Graficos
- Mapa de sombras maior com filtro PCF: `MapSize=Auto` usa 4096 no exe GOG (4 GB de espaco; borda lisa, sem custo de FPS
  nem de espaco medido) e 2048 no exe Steam (2 GB, ja no limite); distancia das sombras configuravel.
- Fontes nitidas no HUD (`[HUD] SharpFonts`, ligada por padrao desde 16/12/2026; F5 alterna): `tools/font_hd.py`
  refaz as fontes do proprio jogo em 2x/4x com borda nitida (o instalador gera os arquivos) e o fix troca a textura
  na placa quando o conteudo bate; sem os arquivos fica a fonte original.
- Noites mais bonitas (`[Night]`, tudo desligado por padrao ate o teste com fotos): A noite azul-escura, B mais bloom
  e brilho das lampadas, D sombras a noite mais longe (tabelas do jogo geradas por `tools/night_files.py` em
  `sr2fix_files\noite`, `Tables=1`) e C gradacao so de noite no shader do `[Color]`, guiada pela hora do jogo.
- Borda suave nas sombras (`[Shadows] Soft`, ligada por padrao desde 16/12/2026 com 16 leituras raio 2, sem custo de
  FPS medido): shader nosso no lugar do combinador "intz" do jogo; F6 compara ao vivo. Outro combinador = nada muda.
- Oclusao ambiente propria (SSAO) em resolucao cheia no lugar da do jogo.
- Distancia de desenho: fade da cidade, LOD de carros e arvores, neblina mais distante, detalhe maximo dos modelos.
- Filtro anisotropico ate 16x.
- Gradacao de cor opcional estilo SR1; ceu rosa/roxo no por do sol e no anoitecer.
- Tecla do detalhe maximo (`MaxDetailKey`) passou de F10 para F7: F10 tambem ligava a gradacao de cor.

- Opcoes `[PostFX] BloomStrength` (0 a 100%), `[PostFX] Blur` e `[Cutscene] Letterbox` (faixas pretas), ao vivo no ini e
  na pagina Efeitos do painel. O padrao e o jogo original.

### Controle, camera e interface
- Icones do controle nos prompts e menus, com troca automatica teclado/controle.
- Icones A e X corretos (os desenhos existiam sem nome nos arquivos do jogo); Enter mantido para teclado.
- Atalhos no controle (Back + D-pad) para camera e cores.
- Presets de camera a pe e camera de carro alternativa.
- 16/12/2026: ombro volta a camera original ao correr (`ShoulderSprintReturn=1`), FOV geral (`Fov`, padrao 0) e controle
  da camera do carro que volta sozinha (`CarRecenter`, padrao 0 = do jogo). Mudam ao vivo, tambem pelo painel.
  Ombro, FOV a pe e os tres modos do `CarRecenter` vistos no jogo (GOG).
- Corrigido em 16/12/2026: o FOV do carro subia a cada entrada num veiculo (`CarFov` e `Fov` eram somados de novo) e a
  camera em uso podia parar de receber os ajustes do carro. Conferido repetindo as escritas do jogo
  (`tools/car_cam_sim.py`); falta ver dirigindo.
- Painel do fix na tela (`[Overlay]`, 16/12/2026): F4 ou Back + D-pad para baixo abre; muda as funcoes pelo
  controle e grava so a chave alterada no ini (copia `sr2fix.ini.bak`); avisos de 2 s quando F5-F11 ou os atalhos
  do controle alternam algo. Desenho proprio, sem biblioteca de fora. Desfazer: `Enabled=0`.
  Visual: vidro escuro, borda lilas/dourada, flor-de-lis, grupos, chaves, sliders e
  seletores (GDI+ do Windows, fade; previa fora do jogo com `overlay_preview`).

- `[Overlay] Language` (`Auto`, `pt-BR` ou `en`): painel e avisos em portugues ou ingles, na hora. `Auto` segue o Windows.
- O que voce alterna com F5, F6, F7 ou F10 continua assim quando outra opcao muda no painel ou no ini. Antes, qualquer mudanca devolvia as quatro ao valor do ini.
- Opcao `[Camera] CarSlideCamera` (padrao = jogo): 0 tira o giro da camera no freio de mao.

### Suporte a mods
- Pasta de arquivos soltos (`sr2fix_files`) que substitui arquivos do jogo e dos `.vpp_pc` sem altera-los.

### Correcoes de defeitos do proprio fix
- Camera tremia por ate 1 s ao entrar no carro e nas trocas de camera a pe: o acerto da camera em uso (16/12/2026)
  escrevia no meio da transicao do jogo. Agora espera a transicao terminar.
- SSAO trocava a textura errada e desenhava um quadrado branco nos marcadores com a camera de cima.
- Prompts voltavam para teclado por entrada fantasma logo depois do uso do controle.

- Fechamento dos eventos de arquivo parou de funcionar quando a pasta de arquivos soltos entrou (hooks em cadeia): handles 367 -> 46.613 em 50 min. Corrigido em 12/12/2026: 874 handles estaveis em 10 min de passeio.
- Diagnostico de memoria derrubava o jogo quando faltava memoria. Corrigido.

### Fase 1 (em andamento, 11/12/2026 em diante)
- Nucleo unico de patch: assinatura com exatamente 1 ocorrencia, bytes originais guardados, cada patch no log (antes -> depois), restauracao.
- Identificacao do exe ao abrir (Steam, GOG, mesma compilacao modificada, desconhecido).
- Medido: a 60 FPS o jogo usa 67,5% de um nucleo somando todas as threads (nenhum nucleo preso); frame time 16,67 ms com desvio 0,00.
- Teste longo no exe da Steam (2 GB) com tudo no maximo: 1.905 MB usados logo apos carregar; queda por falta de memoria aos 53 min. No exe da GOG (4 GB): ~1.900 MB usados, 2.186 MB livres.

### Verificado e sem necessidade de correcao (neste PC)
- Agua preta ao longe: nao reproduz.
- Brilho do sol sumindo depois de salvar: nao reproduz.
- Shaders a noite no nivel do dia (`ShaderNight`): sem diferenca visivel, ~3% de FPS a menos; fica desligado.

### Pendente
- Fase 1 (estabilidade e frame pacing), Fase 2 (fisica e engine), Fase 3 (qualidade de vida).
