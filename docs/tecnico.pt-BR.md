# Notas técnicas do SR2Fix

[English](technical.md) | **Português (Brasil)**

Diário técnico: como cada correção funciona, o que foi medido e como desfazer. As seções estão na ordem em que foram escritas, então um trecho antigo pode ter sido completado por outro mais abaixo. As medições são de um único PC.

Os scripts de teste no jogo (`tools/test_*`, `game_drive.ps1` e afins), as ferramentas de análise e as pastas `research/` e `reports/` citados aqui não fazem parte do repositório público. Eles dependem do PC de desenvolvimento ou mostram conteúdo do jogo.

## Estrutura

```
src/proxy    proxy da dinput8.dll
src/core     início em fases, config, log, crash, núcleo de patch
src/hooks    hook de IAT
src/fixes    uma correção por arquivo
src/shaders  shaders próprios (HLSL)
src/util     informações do sistema, SHA-256
config/      sr2fix.ini (português) e sr2fix.en.ini (inglês)
tests/       testes automáticos
tools/       instalador e geradores de arquivos opcionais
```

O fix inicia em duas fases. No `DllMain`: config, log, crash handler e hooks de IAT. Na primeira chamada do jogo a `Direct3DCreate9` ou `DirectInput8Create`, com o código do jogo já carregado: assinaturas e patches em memória. Um patch só é aplicado quando a assinatura tem exatamente uma ocorrência; senão o log avisa e fica o comportamento original. Quando o jogo chama `ExitProcess`, os resumos da sessão vão para o log; o `DLL_PROCESS_DETACH` não faz nada.

## Marco 2: relogio do jogo (06/12/2026)

- **Medicao** (`[Timing] Measure=1`; o script `tools\probe_run.ps1` roda tudo sozinho): hooks de IAT so de observacao em QPC/QPF/GetTickCount/Sleep/GetProcAddress, frame time pelo `Present` e varredura de `rdtsc` no .text decifrado.
- **Causa confirmada no disassembly** (`tools\re\`; o dump fica so local em `re\`, fora do git): a funcao em `0xBF9BA0` le QPF e grava QPF/1.000 e QPF/1.000.000 usando `__aulldiv` (divisao inteira, `0xCB2370`). Os resultados sao usados em ~60 pontos do jogo. Se QPF nao for multiplo de 1 MHz, o tempo truncado faz o jogo acelerar (3.579.545 Hz -> +19%).
- **Nesta maquina QPF = 10.000.000 Hz**, entao o bug nao ocorre aqui.
- **Correcao** (`[Timing] Enabled=1`): o jogo passa a ver QPF = 10 MHz e QPC convertido na mesma escala (`src/fixes/qpc_math.h`, testado). Nao tem efeito quando QPF ja e multiplo de 1 MHz.
- **Achado para os Marcos 4/5:** uma thread do jogo (laco em `0x521000`) chama `Sleep(0)` + QPC + QPF de 0,5 a 1,5 milhao de vezes por segundo, ocupando um nucleo inteiro. As funcoes de `rdtsc` (`0xBF9DD0`, `0xC4B830`, `0xBF9DE0`) nao tem chamadas diretas e parecem codigo de profiling sem uso.

## Marco 3: janela sem bordas e Alt+Tab (06/12/2026)

- `[Window] Enabled=1`: no `CreateDevice`/`Reset` o jogo passa a abrir em modo janela, numa janela `WS_POPUP` do tamanho do monitor escolhido (`Monitor=n` = `\\.\DISPLAYn`). O adaptador D3D do mesmo monitor e escolhido automaticamente.
- A janela e protegida (subclass do wndproc) contra o jogo mudar estilo ou posicao; minimizar ao perder o foco e bloqueado; o cursor so fica preso na janela com o jogo em foco.
- O backbuffer continua na resolucao escolhida no jogo; o D3D escala para a janela. Para imagem nitida, escolha a resolucao do monitor nas opcoes do jogo.
- Teste automatico (`tools\window_test.ps1`): janela em -2560,0 2560x1440 no DISPLAY2, estilo popup, Alt+Tab para fora e de volta sem minimizar e sem crash, ~92 FPS antes e depois. A tela preta na 2a captura acontece tambem sem Alt+Tab (e um trecho da intro).

## Marco 4: limitador de FPS e frame pacing (06/12/2026)

- `[FrameLimit] Enabled=1`, `Fps=20..240` (padrao 60): no hook de `IDirect3DDevice9::Present`, cada quadro espera ate o seu prazo antes de ir para o D3D. O prazo avanca exatamente 1/fps a partir do anterior (o ritmo nao deriva); se um quadro atrasar mais de um periodo inteiro (carregamento, Alt+Tab), o ritmo recomeca do agora, sem rajada de quadros.
- A espera usa um timer de alta resolucao do Windows (`CREATE_WAITABLE_TIMER_HIGH_RESOLUTION`, Windows 10 1803+) ate 1 ms antes do prazo e termina com um spin curto. O limitador usa o relogio real, mesmo com `[Timing] Enabled=1`.
- `StatsSeconds=N` grava no log, a cada N segundos, frame time medio, mediana, p99 (1% low), min, max, desvio e picos. Funciona com o limitador desligado.
- Matematica do pacing em `src/fixes/pacing_math.h`, com testes unitarios.
- Teste automatico (`tools\frame_test.ps1 [-Fps n] [-NoLimit]`, no menu, ini restaurado no fim):
  - sem limitador: 83 a 93 fps, frame time entre 7,4 e 15,4 ms, desvio 1,3 ms;
  - com 60 fps: 60,0 fps, frame time entre 16,56 e 16,78 ms, desvio 0,00 ms. Os trechos a 31 fps sao a intro em video, que o proprio jogo limita.
- O frame time e medido no momento em que o quadro e entregue ao D3D, nao na tela. Mantenha 60: o ARCHITECTURE.md registra que a fisica (Havok) quebra acima de 60 fps.

## Resolucao nativa no menu de video (06/12/2026)

- O menu "Choose Resolution" nao consulta o DirectX: usa uma tabela fixa de 14 resolucoes no exe (14 larguras seguidas de 14 alturas, de 640x480 ate 2048x1536). Sem 2560x1440, o jogo rodava em 2048x1536 (4:3) esticado.
- `[Resolution] Enabled=1`: a tabela e achada por busca dos proprios valores (padrao unico, nenhum endereco fixo) e a ultima entrada vira a resolucao atual do monitor do `[Window]` (ou `Width`/`Height` do ini). Roda no `DllMain`: e dado inicializado, que o SteamStub nao cifra, e o jogo le a tabela antes de criar o D3D.
- Os rotulos vem de um script Lua da interface com textos fixos. Uma thread de prioridade minima troca o texto "2048x1536" pelo novo (mesmo tamanho, 9 caracteres) nas copias em memoria; como a interface e recriada ao carregar um save, a busca continua (rapida nas areas ja conhecidas a cada 2 s, completa a cada 10 a 30 s, ~0,9 s de um nucleo).
- Testado no jogo (`tools\game_drive.ps1`, que abre o jogo, manda teclas, tira capturas e restaura o ini): menu mostra 2560x1440, o jogo avisa "Widescreen change", e ao reabrir o `CreateDevice` pede 2560x1440.
- O jogo guarda a escolha como largura x altura. Com o fix desligado, 2560x1440 nao esta na tabela original; escolha outra resolucao antes de desinstalar.

## Marco 5: diagnostico de memoria e travadas (06/12/2026)

- `[MemDiag] Enabled=1` (`ReportSeconds`, `SpikeMs`): so observa. A cada N segundos grava memoria privada, working set, handles, o espaco de enderecamento de 32 bits (usado, livre, maior bloco livre, por tipo, maiores modulos e alocacoes) e as 5 threads que mais usam CPU, com o endereco de inicio. Cada travada (quadro >= SpikeMs e >= 3x a mediana recente) entra no log com as leituras de disco daquele quadro (hooks de `ReadFile`/`CreateFileA` na IAT do exe e do DFEngine).
- Primeira medicao (save carregado no esconderijo, 2560x1440, 60 fps):
  - **Espaco de enderecamento:** 1,76 a 1,80 GB usados dos 2 GB; maior bloco livre 140 MB. E o maior risco de crash (sem LAA nao da para subir o teto). Drivers da NVIDIA ocupam ~130 MB (nvgpucomp32 85 MB, nvd3dum 43 MB); a maior alocacao do jogo tem 282 MB.
  - **Disco:** o jogo abre o arquivo `.vpp_pc` de novo a cada leitura (19,5 mil `CreateFileA` ao carregar um save, 13 mil so do `common.vpp_pc`). Nenhuma leitura cai na thread de render.
  - **Travadas:** so no carregamento (pior 515 a 541 ms), todas em quadros com leitura de disco em outra thread. Parado no esconderijo, nenhuma.
  - **CPU:** render ~24% de um nucleo; a thread do laco com `Sleep(0)` (inicio `sr2_pc.exe+0x120790`) 2 a 11%.
- Falta medir andando e dirigindo pela cidade (streaming), que e onde aparecem as travadas e crashes relatados.

## Marco 5b: vazamento de handles (07/12/2026)

- O diagnostico mostrou os handles do processo subindo sem parar (2,6 mil para 5 mil em 4 minutos). Eram eventos:
  a rotina de abrir arquivo do jogo cria um evento para leitura assincrona e a rotina de fechar fecha so o arquivo.
  Eram ~2 mil eventos perdidos por save carregado, mais o streaming da cidade.
- Correcao (`src/fixes/io_fix.cpp`, `[Stability] CloseFileEvents=1`): hooks de IAT em CreateFileA, CreateEventW e
  CloseHandle. Quando o jogo cria o evento logo depois de abrir um arquivo, na mesma thread e na mesma funcao, o
  evento fica ligado ao arquivo e e fechado quando o jogo fecha o arquivo. Nenhum byte do exe e alterado.
- Resultado: depois de carregar o save, 237 eventos abertos (antes ~1.700) e estavel; 1.981 de 1.981 fechados.
- Desfazer: `CloseFileEvents=0` no sr2fix.ini (ou desinstalar o fix).
- Manter os `.vpp_pc` abertos foi avaliado e descartado: as 19,5 mil aberturas por carregamento somam ~0,4 s, e
  compartilhar a posicao do arquivo entre leituras traria risco de dados corrompidos.

## Cores estilo SR1 (07/12/2026)

- `[Color]` no sr2fix.ini (`src/fixes/color_grade.cpp`, shader `src/shaders/color_grade.hlsl`): antes de cada quadro ir
  para a tela, o back buffer e copiado para uma textura e redesenhado com o nosso pixel shader: saturacao, vibrancia,
  contraste, exposicao, tom roxo nas areas claras e azuladas (ceu) e um leve tom nas sombras.
- `ToggleKey` (padrao F10) liga e desliga na hora para comparar. Todos os valores sao ajustaveis no ini.
- Para salvar e restaurar o estado do jogo, o device e criado sem `D3DCREATE_PUREDEVICE` (so quando `[Color]` esta
  ligado). O shader e compilado no build com o `fxc` do Windows SDK.
- Limite: vale para a imagem inteira, entao o HUD tambem ganha um pouco de cor. Roxo so no por do sol depende de achar
  a hora do jogo (proxima etapa).
- Desfazer: `Enabled=0` em `[Color]`.

## Botoes do controle nos prompts (07/12/2026)

- `[Prompts]` (`src/fixes/prompt_fix.cpp`): o jogo monta a imagem da tecla dos prompts ("Press [E] to...") numa
  funcao propria, a partir da tabela de comandos {tecla, botao do pad}. O fix acha essa funcao por padrao de bytes
  (a partir do texto `[image:ui_ctrl_PC_key_%s]`), instala um desvio no inicio dela e, com o controle em uso,
  devolve o icone do Xbox 360 do botao ligado ao mesmo comando (`ui_ctrl_360_*`, que ja existem no jogo).
- `Mode=auto`: o ultimo dispositivo usado decide (controle pelo XInput; teclado/mouse por GetLastInputInfo).
  `Mode=pad` sempre controle; `Mode=keyboard` ou `Enabled=0` desliga.
- O desvio e feito na memoria depois que o SteamStub decifra o codigo; o exe em disco nao muda.
- Modo automatico (09/12/2026): o teclado/mouse conta pelo que o DirectInput do jogo recebe (`src/fixes/kbm_watch.cpp`:
  o proxy desvia `CreateDevice` e, nos dispositivos de teclado e mouse, `GetDeviceState`/`GetDeviceData`, so lendo).
  `GetLastInputInfo` do Windows avancava sozinho e fazia os prompts voltarem para o teclado com o controle em uso;
  agora ele so vale se o jogo nunca ler teclado/mouse pelo DirectInput.

## Camera a pe com presets (07/12/2026)

- `[Camera]` (`src/fixes/camera_fix.cpp`): o `camera_free.xtbl` do jogo vira na memoria uma lista de "submodos" de
  44 bytes (ponto de mira, limites de elevacao, FOV, distancia, deslocamento lateral...). O fix acha essa lista por
  padrao (faixas de valores plausiveis, sem endereco fixo) e altera so os submodos a pe (normal, correndo e
  interior). Tambem atualiza as copias do submodo ativo, para o preset valer na hora.
- F9 (`ToggleKey`) troca: original, longe (distancia x1.4 e FOV +10), ombro direito, ombro esquerdo
  (deslocamento 0.6 m, distancia x0.8). Tudo ajustavel no ini; `StartPreset` escolhe o preset ao abrir.
- Carro estilo GTA 4 (`CarStyle=1`, F8 troca com o original): ao entrar num veiculo o jogo grava a distancia e a
  altura daquele veiculo no submodo "vehicle driver"; o fix percebe a regravacao e aplica distancia x1.2, angulo de
  cima x0.4 (camera mais baixa, mais horizonte), ponto de mira +0.3 m e FOV +5 (`CarDistance`, `CarPitch`,
  `CarHeight`, `CarFov`).
- Tremida leve no carro (`Shake=1`): o bloco ativo da camera fica na imagem do exe como [submodo atual][de][para]
  seguido da posicao do alvo; o fix acha esse bloco por padrao, mede a velocidade pela posicao a cada quadro e, de
  `ShakeStart` (90 km/h) a `ShakeFull` (170 km/h), balanca o ponto de mira ate `ShakeAmount` (0.05 m) com senos de
  frequencias diferentes. So no carro; abaixo da velocidade nada muda.
- Ombro ao correr (`ShoulderSprintReturn=1`): os submodos de corrida ("sprint", "interior sprint", reconhecidos pela
  transicao de 0.3 s e pelo flag) ficam com a camera original, entao o ombro volta quando o personagem para de correr.
- FOV geral (`Fov`, -20 a 40 graus, padrao 0): somado a todos os presets, a pe e no carro. A mira nao muda.
- Camera do carro que volta sozinha (`CarRecenter`: 0 do jogo, 1 demora 10 s, 2 nunca; `src/fixes/car_recenter.cpp`):
  o jogo pede a uma funcao quantos ms a camera fica onde o jogador deixou; ela e achada por AOB (1 ocorrencia) e
  desviada. Com 0, ou fora de veiculo, a funcao do jogo roda inteira.
- O jogo regrava o submodo do carro a cada entrada, menos o FOV. O fix so aceita como original os campos que o jogo
  mudou (`Recover`) e refaz a copia em uso pelo indice do submodo ativo (`SyncActive`).
- O acerto da copia em uso so roda com a transicao entre submodos terminada. De 16/12 de manha ate a tarde ele tambem
  escrevia no meio da transicao, e a camera tremia por ate 1 s ao entrar no carro e nas trocas de submodo a pe.
- Giro no freio de mao (`CarSlideCamera`, 1 = do jogo, 0 = sem; `src/fixes/car_slide.cpp`): troca so o teste de
  derrapagem da camera (AOB, 1 ocorrencia). Fisica e nitro nao mudam.
- As quatro opcoes mudam ao vivo (ini ou painel, pagina Camera). Teste a pe: `tools/test_camera.ps1`.
- So altera valores na memoria; desfazer: `Enabled=0` (ou `CarStyle=0`/`Shake=0` so para o carro), ou F9/F8 com o
  jogo aberto.

## Atalhos no controle (07/12/2026)

- `[Pad]` (`src/fixes/pad_shortcuts.cpp`): hook na IAT do `XInputGetState` (xinput1_3) do jogo. Segurando **Back**:
  D-pad direita = preset da camera a pe (F9), cima = cores (F10), esquerda = camera de carro (F8), baixo livre.
  Cada direcao e configuravel (`camera`, `carcamera`, `color`, `none`).
- Enquanto Back esta segurado o jogo nao ve Back nem o D-pad (nao abre o mapa nem troca arma). Back sozinho chega ao
  jogo quando e solto (um toque de 150 ms). Desfazer: `Enabled=0`.

## Medicao dos pools de memoria (07/12/2026)

- `[MemDiag] Pools=1` (`src/fixes/pool_diag.cpp`), so leitura: acha as classes de pool do jogo pela RTTI do exe
  (`.?AVmempool@@` e afins: nome -> TypeDescriptor -> CompleteObjectLocator -> vtable), lista os objetos de pool na
  imagem do exe e le uso/tamanho pelos getters da vtable (conferidos antes de chamar). No log: aviso quando um pool
  passa de 98%, relatorio a cada `PoolReportSeconds` e resumo com o pico de cada pool ao fechar o jogo.
- Pools com "gpu" no nome so contabilizam memoria de video (sem ponteiro proprio); nao ocupam os 2 GB do processo.
- Avisos do proprio jogo (08/12/2026): o jogo formata e descarta mensagens como `Mempool %s is out of memory...` e
  `Mempool "%s" not large enough!`. Com `Pools=1`, um desvio no inicio das duas funcoes que recebem esse texto
  (achadas pelo texto e pelo `push texto / call funcao`, sem endereco fixo) copia a mensagem para o log como
  `[Pools] Aviso do jogo` e segue para a funcao original. As 20 primeiras de cada tipo vao para o log, depois uma a
  cada 100, e o total sai no resumo ao fechar. Desfazer: `Pools=0`. Nada muda no disco do jogo.

## Distancia de desenho (experimental, 07/12/2026)

- `[Draw]` mantem a variavel interna "City Render Fade Dist Scale" (achada pela tabela de eventos de cutscene do
  jogo). Nos testes ela nao mudou nada visivel no jogo normal, por isso vem desligada.

## Distancia das sombras (08/12/2026)

- `[Draw] ShadowDistance` (metros, padrao 250; 0 = o jogo decide) mantem a variavel interna "City Shadow Dist"
  nesse valor. Ela e achada pelo nome na tabela de variaveis de debug do jogo, sem endereco fixo. O jogo usa -1
  ("padrao"), que vira 125 m. Vale mesmo com `[Draw] Enabled=0`.
- Efeito colateral: a mesma textura de sombra cobre uma area maior, entao as sombras ficam um pouco mais borradas
  e custam um pouco de FPS.
- Desfazer: `ShadowDistance=0` (ou apagar a linha). A mudanca e so em memoria, nada no disco do jogo.

## 4 GB (pesquisa de 06/12/2026)

- O `CheckSum` do cabecalho PE do exe e 0, entao o SteamStub nao usa o checksum do Windows: ele faz a propria verificacao de integridade do arquivo, e qualquer byte alterado gera `Application load error 3:0000065432`.
- O limite de 2 GB de um processo 32-bit e definido pelo Windows na criacao do processo, a partir da flag do arquivo. Nao ha API, shim de compatibilidade ou hook em memoria que mude isso depois.
- Conclusao: com o exe da Steam e o SteamStub intacto, nao ha como ter 4 GB. O caminho e reduzir o uso de memoria (Marco 5).

## Foto de dentro do jogo para testes (09/12/2026)

- `src/fixes/screenshot.cpp`: no Present (depois da gradacao de cor), se existir `sr2fix_shot.req` na pasta do jogo,
  copia o backbuffer do Direct3D e grava um BMP com metade do tamanho no caminho escrito no arquivo, e apaga o
  pedido. Funciona com o monitor em descanso, quando a captura do Windows sai branca.
  `tools\game_drive.ps1 shot` usa isso e so cai na captura da tela do Windows se o jogo nao responder.
- Sem o arquivo de pedido nada acontece (so um teste de existencia de arquivo a cada 10 quadros).

## Recarregar o ini com o jogo aberto (09/12/2026)

- Uma thread olha a data do `sr2fix.ini` a cada segundo. Quando muda, le de novo e aplica na hora: `[Color]`
  (valores e liga/desliga), `[Camera]` (presets, carro, tremida; reaplicados na hora), `[Pad]`, `[Prompts]`
  (Mode e Buttons), `[Draw] ShadowDistance` e `[FrameLimit] Fps`. O log diz o que foi aplicado (`[Ini]`).
- So vale reiniciando: ligar algo que comecou desligado (Color, Camera, Pad, Prompts, FrameLimit), `[Log]`,
  `[Window]`, `[Resolution]`, `[MemDiag]`, `[Crash]`, `[Draw] Enabled/FadeScale`. O log avisa quando um desses mudou.

## Pular os videos de abertura (09/12/2026)

- `[Startup] SkipIntro=1` (padrao): desvio no IAT do exe para `binkw32!BinkOpen` que falha so para os arquivos
  `logo_*.bik` (THQ e Volition). O proprio jogo trata a falha e segue para a tela legal e o menu. Os outros videos
  tocam normalmente. Nada muda no disco. Desfazer: `SkipIntro=0`.

## Pasta de arquivos soltos (09/12/2026)

- `[Files] Enabled=1`, `Folder=sr2fix_files`: um arquivo em `<pasta do jogo>\sr2fix_files` (subpastas valem) substitui
  o arquivo de mesmo nome que o jogo carregaria, seja solto no disco ou de dentro de um `.vpp_pc`.
- Como: desvio no IAT do exe para `CreateFileA` (redireciona aberturas so de leitura) e um desvio na funcao de busca
  de arquivo do jogo (achada por padrao de bytes) que, para nomes presentes na pasta, usa a busca de disco do proprio
  jogo antes dos pacotes. Pasta vazia ou ausente: nenhum desvio e instalado. A pasta so e lida ao abrir o jogo.
- Os `.vpp_pc` originais nao sao tocados. Desfazer: apagar os arquivos da pasta ou `Enabled=0`.
- `tools/vpp.py` lista e extrai (so leitura) arquivos de um `.vpp_pc` sem compressao, para usar como base.
- Testado: `credits.xtbl` (de dentro do `patch.vpp_pc`) editado na pasta aparece nos creditos do menu.

## Sombras mais nitidas e suaves (09/12/2026)

- O jogo cria o mapa de sombras como textura de profundidade D24S8 de 960x960 (fixo no codigo) e desenha nele com
  viewport de 960. `[Shadows] MapSize=Auto` (padrao: 4096 no exe GOG de 4 GB, 2048 no exe Steam de 2 GB; ou um numero de 960 a 4096): o desvio em `CreateTexture`/`CreateRenderTarget`
  do device cria o mapa e o alvo de cor do tamanho pedido, e `SetViewport`/`SetScissorRect` sao escalados enquanto o
  mapa esta ligado. Se a placa recusar o tamanho, volta para 960.
- `PCF=1`: no estagio onde o mapa e lido, o filtro fica LINEAR (a placa compara a profundidade em 2x2, bordas sem
  escadinha). O jogo pedia filtro anisotropico (3) no MIN.
- Borda suave (`Soft=1`, ligado no ini padrao desde 16/12/2026 com 16 leituras raio 2): no `CreatePixelShader` o fix reconhece o combinador de sombras "intz" do jogo
  (976 bytes, FNV-1a do bytecode) e cria o nosso (`src/shaders/shadow_soft.hlsl`): mesmo calculo do original, mas
  8/12/16 leituras (`SoftTaps`) num disco de raio `SoftRadius` texels, com vies `SoftBias` e disco girado por pixel
  (`SoftNoise`). Parametros em c220. `SoftToggleKey` (F6) alterna com o original. Vale ao vivo. Sem o combinador
  reconhecido (outra placa/variante) nada muda e o log diz.
- So vale ao abrir o jogo. Desfazer: `MapSize=960`, `PCF=0`.
- Testado: com 4096 + PCF a sombra do poste fica mais fina e com borda limpa; sem erros de render no log.
- `game_drive.ps1 shot -Name x_full` grava a foto em tamanho cheio.

## Noites mais bonitas (15/12/2026)

- Plano e pesquisa: `research/plano-noites.md`. Tudo desligado por padrao; cada item liga sozinho.
- A, B e D mudam tabelas do jogo. `tools/night_files.py <pasta do jogo>` le os valores de `[Night]` (ou
  `--sky/--bloom/--glares/--shadows`) e grava em `sr2fix_files\noite` versoes editadas de `time_of_day.xtbl` e
  `weather_time_of_day.xtbl` (trechos Night/EndNight e night/endnight do clima), `glares.xtbl` e
  `gameplay_constants.xtbl`. A base e a tabela de `sr2fix_files\lod` quando existe (neblina e por do sol continuam
  valendo). So le os `.vpp_pc`.
  - A `Sky` (0..1): lua branco-azulada, ambiente/ceu/neblina/nuvens azul-escuros, mais saturacao e menos bleach.
  - B `Bloom` (Amp_Value x B, raio x raiz(B)) e `Glares` (raio da corona de postes, holofotes e lampadas da cidade;
    nao mexe em sol, carros, sirenes, armas).
  - D `ShadowDistance`: `Night_Shadow_Dist` (o jogo usa 60 m; o dia usa 125 m).
  - `Tables=1` faz o fix usar a pasta (os arquivos dela vencem os de `lod`); `Tables=0` a ignora. O log diz se a
    pasta foi gerada com outros valores que os do ini (`_noite.txt`).
- C `Grade=1`: gradacao so de noite no mesmo shader do `[Color]` (agora `ps_2_a`; vale com `[Color] Enabled=0`):
  sombras azuladas, pretos mais fundos, saturacao, luzes quentes preservadas. O peso segue a hora do jogo: sobe das
  19h as 21h, cheio ate 5h, some ate 7h. De dia nao desenha nada (custo zero). F10 liga/desliga; valores ao vivo.
  - Hora do jogo: bytes de hora e minuto lidos pelo codigo da funcao Lua `set_time_of_day` (assinatura em
    `src/fixes/night_math.h`, unica no exe GOG, hora em 0x140E72C). Sem a assinatura a gradacao da noite fica
    desligada e o log avisa.
- Teste: `tools/test_noite.ps1` (~17 min, 5 rodadas: original, A 0.5, A 1.0, A+B+D, C; 23h em 3 distritos e chuva)
  com grade lado a lado (`tools/night_grid.py`). Tambem roda no fim de `tools/test_combo.ps1` (`-SkipNight` pula).
- Desfazer: `Tables=0` e `Grade=0` (ou apagar `sr2fix_files\noite`).

## Fontes nitidas no HUD (15/12/2026)

- A interface do jogo e feita para 1280x720 e esticada ate a tela. As fontes sao atlases DXT de 512x512 (letras de
  ~24 px, alfa de 4 bits): 2x em 1440p e 3x em 4K, com borda macia. As fontes `_n` sao as letras brancas; as `_s`
  sao a sombra preta borrada desenhada atras.
- `tools\font_hd.py <pasta do jogo>` le as fontes latinas dos pacotes (so leitura) e grava em
  `sr2fix_files\fonts_hd` versoes 2x e 4x (`.sr2font`: cabecalho com o hash da original + DXT5 com mipmaps). As
  letras brancas tem a borda refeita (o alfa e ampliado e o contorno 0,5 vira uma borda de largura fixa, mesmo peso
  do traco); a sombra so e ampliada suave. Nenhuma fonte de fora. `--remove` apaga a pasta.
- `[HUD] SharpFonts=1` (ligado no ini padrao desde 16/12/2026; o `install.ps1` gera as fontes): o fix acompanha as texturas DXT3/DXT5 que o jogo cria com o tamanho de uma
  fonte, le o nivel 0 (so leitura) na primeira vez que sao ligadas e, se o hash bater com um `.sr2font`, entrega a
  versao HD no `SetTexture`. As coordenadas das letras sao proporcionais, entao o layout nao muda. Sem arquivo, com
  hash diferente ou erro: fica a original. `FontScale=Auto` usa 4x acima de 1440 linhas no exe GOG e 2x no resto.
  `FontToggleKey` (F5) alterna ao vivo. `FontDiag=1` so registra no log como o jogo carrega essas texturas.
- Ligar/desligar vale na hora (tecla, ini ou painel) se o jogo abriu com `SharpFonts=1`; escala e diagnostico so
  ao abrir o jogo. Desfazer: `SharpFonts=0`.

## Painel e avisos na tela (overlay, 16/12/2026)

- Visual refeito por uma imagem de exemplo (16/12/2026): painel alto a esquerda (470x524 em base 1280x720,
  x2 em 1440p, x3 em 4K, `Scale` multiplica), vidro escuro com brilho roxo no topo, borda lilas -> dourado,
  flor-de-lis dourada (desenho proprio em vetor) com "SR2 FIX" e versao/exe, abas com sublinhado roxo, grupos com
  titulo, chaves em pilula, sliders com botao redondo, seletores com setas e rodape com relogio, FPS e os botoes em
  contorno. Abre e fecha com fade de 120 ms. `tools/overlay_preview.exe <foto> <saida.png> [ini] [pagina] [linha]`
  desenha a previa fora do jogo com o mesmo codigo (`research/overlay_visual_exemplo/pagina_*.png`).
- Desenho no `Present` do D3D9, depois da gradacao de cor e da foto do fix. O visual e feito pelo GDI+ do proprio
  Windows (`overlay_draw`, antialias, Segoe UI) em imagens que viram texturas MANAGED do tamanho exato em pixels:
  fundo (refeito so quando muda o tamanho da tela), abas e linhas (a cada entrada), FPS e hora (2x por segundo) e
  um aviso por textura. Nenhuma biblioteca de fora; o `gdiplus.dll` so e carregado quando o painel desenha. Estado
  do jogo salvo e restaurado com state block, como no `[Color]`; com nada na tela nao desenha nada.
- Avisos de 2 s centrados no alto da tela (o canto direito tem o dinheiro e a vida do HUD; com o painel aberto,
  centrados no espaco ao lado dele) quando um atalho alterna algo ou o painel muda um valor: F5 fontes, F6 borda suave, F7 detalhe maximo, F8
  camera do carro, F9 camera a pe, F10 cor, F11 distancia de desenho, e os atalhos Back + D-pad (`Notify=0` desliga).
- Painel: `Key` (F4) ou Back + D-pad para baixo (`[Pad] Down=overlay`). Paginas Imagem, Sombras e luz, Camera,
  Desempenho e Painel, cada uma com 1 ou 2 grupos. D-pad/setas escolhem e mudam (segurar repete), A/Enter alterna, LB RB/PgUp PgDn/Tab trocam
  de pagina, B/Esc fecha. Rodape: FPS, hora do jogo (relogio achado por assinatura, `game_clock`), exe e versao.
- Com o painel aberto o jogo nao recebe D-pad, A, B, X, Y, LB, RB e Back do controle (filtro no mesmo desvio do
  `XInputGetState` dos atalhos); botoes ainda segurados ao fechar so chegam ao jogo depois de soltos. O teclado
  continua chegando ao jogo (ele le pelo DirectInput); por isso o controle e o caminho indicado.
- Cada mudanca grava so a sua chave no `sr2fix.ini` (comentarios e ordem preservados, `ini_edit.h`), meio segundo
  depois da ultima mudanca, por arquivo temporario + troca. Antes da primeira gravacao da sessao: `sr2fix.ini.bak`.
  A releitura do ini (a cada 1 s) aplica; o painel marca "(ao reabrir)" no que so vale abrindo o jogo de novo
  (mapa de sombras, tabelas de LOD e da noite, camera inicial, pular videos, e o que depende de um modulo que nao
  estava ligado ao abrir). Ini editado a mao com o painel aberto: o painel rele.
- Reset do device: o state block e solto e recriado; as texturas (MANAGED) ficam. Alt+Tab fecha o painel. Tela cheia,
  janela ou sem borda: o tamanho vem do back buffer a cada quadro.
- Idioma (`Language`: `Auto`, `pt-BR` ou `en`): os textos do painel e dos avisos ficam em `src/fixes/ui_lang.h`, com o
  portugues como chave e o ingles como traducao. Vale na hora; `Auto` segue o Windows.
- Desfazer: `[Overlay] Enabled=0` (vale ao abrir o jogo; nada desenhado e o controle volta a passar direto).

## Blur, bloom e faixas das cutscenes (16/12/2026)

`src/fixes/post_fx.cpp`. O padrao das tres e o jogo original; mudam ao vivo (ini ou painel, pagina Efeitos).

- `[PostFX] BloomStrength` (0 a 100%): troca o pixel shader que junta o bloom a cena (reconhecido pelo bytecode inteiro)
  por um igual com o bloom multiplicado. O bloom tambem clareia a cena: com menos, fica mais nitida e mais escura.
- `[PostFX] Blur=0`: pula o blur de tela cheia do menu de pausa e dos efeitos. E a mesma chave da opcao Blur do menu de
  video; com ela desligada no jogo, nada muda.
- `[Cutscene] Letterbox=0`: nao desenha as faixas pretas. A logica da cutscene segue igual; videos `.bik` nao mudam.
- Blur e faixas sao achados por AOB (1 ocorrencia cada). Se algo nao for reconhecido, o log avisa e fica o jogo original.
- Desfazer: `Blur=1`, `BloomStrength=100`, `Letterbox=1`. Teste com fotos: `tools/test_postfx.ps1` (e `-Parte2`).

## Oclusao ambiente propria (SSAO, 09/12/2026)

- O jogo ja calcula um AO, mas em 512x384 (borrado e fraco), e o multiplica na cena antes da agua, dos efeitos e
  do HUD (shader com `AOSampler`/`ColorSampler`). O fix reconhece os shaders do jogo pelos nomes das constantes e,
  no momento em que o jogo liga a textura de AO nesse passo, entrega uma textura nossa em resolucao cheia.
- Entrada: a profundidade linear em metros que o proprio jogo faz a partir do INTZ (`0.15/(1-d)`) e o foco da camera
  que o jogo manda para o AO dele (`ssao_focalLen`, c101). Passadas: AO com 16 amostras (estilo Alchemy, com queda por
  distancia e limite por amostra) e borrao bilateral horizontal e vertical. Shaders em `src/shaders/ssao.hlsl`,
  compilados pelo fxc do Windows SDK.
- `[SSAO] Enabled, Strength, Intensity (padrao 2), Radius (padrao 1.0 m), Debug (1 = so o AO, 2 = profundidade)`.
  Tudo vale ao vivo. Precisa do Ambient Occlusion ligado nas opcoes do jogo (sem ele o jogo nao faz o passo).
- Desfazer: `Enabled=0` volta o AO original do jogo.
- `sr2fix_trace.req` na pasta do jogo grava um quadro inteiro (alvos, shaders, draws) em `sr2fix_trace.txt`;
  os shaders de AO/profundidade do jogo ficam em `sr2fix_dump\` para estudo.


## Icones dos menus no controle (09/12/2026)

- Os scripts dos menus escolhem o icone pela plataforma ("PC" = teclas) e a interface acha o bitmap pelo nome numa
  unica funcao do exe (achada por AOB). Com o controle em uso ([Prompts] Mode auto/pad), o fix troca o nome antes da
  busca: Esc -> B, Ctrl/Shift das abas -> LT/RT, E -> Y, mouse -> analogico direito, Tab -> Back.
- A e X nao tem desenho nos arquivos do PC: `ui_ctrl_360_btn_a` e `_x` apontam para a tecla Enter
  (`bitmap_sheets.xtbl`, folha ui_bms_10). Por isso "Selecionar" continua com o desenho do Enter.
- Desfazer: `[Prompts] Enabled=0` (ou `Mode=keyboard`).

## Pausa do jogo depois de cada quadro (10/12/2026)

- Medido com amostragem da thread de render (`tools/sample_thread.ps1`, so leitura): na rua ela passava ~52% do
  tempo num `Sleep` que o proprio jogo chama logo depois do Present. A conta do jogo: se o quadro anterior passou de
  35 FPS, dorme `(1/35 s - tempo do quadro) / 2`. Isso prende o jogo perto de 75-83 FPS mesmo sobrando PC, e todo
  quadro mais pesado (agua, cidade cheia) cai abaixo de 60.
- O fix acha essa chamada por AOB (`fld; call _ftol; push eax; call [Sleep]; jmp; fld; fcomp`) e a troca por uma
  funcao nossa que nao dorme. O ritmo fica com o `[FrameLimit]` (60 FPS, por causa da fisica do jogo).
- Medido na rua, sem limite: 74 -> 116 FPS (1% low 62 -> 83). Com o limite de 60: 60,0 FPS cravado, sobrando ~70% do
  quadro.
- `[Performance] RemoveGameSleep=1` (vale ao vivo). Desfazer: `RemoveGameSleep=0` volta a pausa original.

## FPS sem foco e espera pelo render (10/12/2026)

- **Sem foco** (Alt+Tab, clicar no outro monitor): o laco do jogo chama `Sleep(50)` a cada volta quando a janela
  perde o foco (flag que o proprio wndproc do jogo marca em WM_ACTIVATE), e o jogo cai para ~17 FPS. O fix acha a
  chamada por AOB e a troca por uma funcao nossa que nao dorme. Medido: 16,7 -> 60,0 FPS com o jogo em segundo plano.
  `[Performance] BackgroundFullSpeed=1`; desfazer: `0`.
- **Espera pelo render**: a thread do jogo espera a de render terminar a fila de comandos com `Sleep(1)`, que na
  pratica dorme ~2 ms. A espera nova confere a mesma condicao do jogo (os dois contadores sao lidos do proprio
  codigo achado por AOB) em volta curta por 0,3 ms e depois em passos de 0,5 ms com timer de alta resolucao, ate
  2 ms por chamada. Medido na rua, sem limite: 112 -> 142 FPS (1% low 81 -> 100). Com o limite de 60, a CPU fica
  igual (73% vs 71% de um nucleo). `[Performance] FastSync=1`; desfazer: `0`. Ambos valem ao vivo.
- O log mostra a cada 5 s quanto tempo o jogo passou esperando o render (`[Perf] Jogo esperando o render`).
- Ferramenta: `tools/sample_thread.ps1 -ThreadId a,b [-AllModules]` (so leitura) amostra onde as threads passam o
  tempo; foi assim que as duas esperas foram achadas.
- **Threads de trabalho** (jobs do jogo, como as sombras): com a fila vazia elas esperam em `Sleep(1)` (1-2 ms na
  pratica), atrasando quem precisa do resultado. A espera nova confere o contador da fila (endereco lido do codigo
  achado por AOB) em passos de 0,5 ms com timer de alta resolucao. Medido na rua, sem limite: ~145 -> ~168 FPS
  (1% low 100 -> 130). Custo com o limite de 60: ~+25% de um nucleo (94% vs 71%). Com passo de 1 ms a CPU fica
  igual ao original, mas o ganho some. `[Performance] FastWorkers=1`; desfazer: `0`. Vale ao vivo.

## Pre-carregar os pacotes na RAM (10/12/2026)

- O disco do jogo (J:, array RAID) le ~190 MB/s. Uma leitura de pedaco da cidade de 11-14 MB fora do cache leva
  60-75 ms, o tamanho das travadas medidas ao dirigir.
- `[Preload] Enabled=1`: ao abrir o jogo, uma thread nossa (prioridade de disco e CPU baixa) le cada `*.vpp_pc`
  inteiro uma vez, em blocos de 1 MB num unico buffer, para o cache de arquivos do Windows. Nao usa a memoria de
  2 GB do jogo e nao grava nada. O jogo abre os pacotes com cache do Windows (flags 0x80 / 0x08000080, sem
  `NO_BUFFERING`), entao as leituras seguintes vem da RAM.
- So roda se a RAM livre for maior que 2x o tamanho dos pacotes + `MinFreeGB` (padrao 8). Com 64 GB: 11,1 GB.
- Medido: com cache frio, 11,1 GB em 63 s (180 MB/s), em paralelo ao carregamento do save, sem atrasar o jogo
  (travadas da entrada no save iguais as de uma abertura com cache quente). Na abertura seguinte: 20 s, quase tudo
  ja no cache. As travadas da entrada no save (60-214 ms) nao sao de disco (0,6-1,2 ms em ReadFile no quadro).
- Desfazer: `[Preload] Enabled=0`.

## Distancia de LOD de carros e arvores (10/12/2026)

- `tools/lod_files.py <pasta do jogo>` le (so le) as tabelas originais dos `.vpp_pc` e grava copias editadas em
  `<pasta do jogo>\sr2fix_files\lod`, que a pasta de arquivos soltos usa no lugar das originais:
  - carros: `LOD_Distance` x2,5 (o modelo simples entrava a 10/20/40 m; agora 25/50/100 m; somem a 300 m em vez de
    120 m, no maximo 1000 m); vale para `vehicle_defaults`, `vehicle_groups` e os veiculos com tabela propria;
  - arvores: `FadeDistance` (`trees.xtbl`) e `Tree_Fade` (`time_of_day.xtbl`) x2 (200 -> 400 m).
  - `--vehicle` e `--trees` mudam os multiplicadores; `--remove` apaga a pasta.
- `[Draw] Tables=1` usa a pasta; `Tables=0` faz o jogo usar as tabelas originais (vale ao abrir o jogo).
- Custo medido sem limite de FPS em 5 pontos da cidade: de 0 a ~10% de FPS; com o limite de 60 nao muda.
- A escala de fade dos objetos da cidade (`[Draw] Enabled`, "City Render Fade Dist Scale") continua desligada: x3
  nao mudou nada visivel nos mesmos 5 pontos.
- Desfazer: `Tables=0`, ou apagar `sr2fix_files\lod`.

## Pre-carregamento da passagem ao jogo (10/12/2026)

- O pre-carregamento le em pedacos de 256 KB e, antes de cada um, espera o jogo ficar 150 ms sem ler do disco
  (desvio no `ReadFile` do exe e do DFEngine.dll so para marcar a hora da ultima leitura do jogo). Num disco lento
  isso evita que a fase espere o pre-carregamento, como na travada de 150 ms do comeco da fase em 10/12.

## Detalhe maximo dos modelos (10/12/2026)

- `[Draw] MaxDetail=1`: objetos que tem varios modelos de detalhe (classe `rl_lod_mesh_inst` do jogo: carros,
  pessoas, objetos da cidade com LOD) usam sempre o modelo mais detalhado. Como: a funcao do jogo que escolhe o
  modelo pela distancia (achada por padrao de bytes) recebe um salto para uma copia nossa, fiel a original, que
  devolve o modelo 0 quando ligado. `MaxDetailKey` (F7) alterna ao vivo; o log conta a cada 30 s quantas escolhas
  subiram de detalhe.
- Medido em 5 pontos da cidade: 4 a 8% das escolhas por quadro sobem de detalhe; FPS e memoria sem mudanca medivel.
- Os predios ao longe nao mudam: sao os pedacos de baixa resolucao da cidade, trocados pelos completos conforme o
  streaming carrega (limitado pela memoria de 32 bits; ~150 MB livres em jogo).
- `[Draw] ShaderNight=1`: o jogo baixa o detalhe dos shaders das 19h as 7h (`Shader_LOD` em
  `gameplay_constants.xtbl`); ligado, troca `neg al; sbb eax,eax` por `xor eax,eax` na funcao que decide pela hora
  (mesmo nivel do dia, o que as cenas do jogo usam em "Shader LOD Force Highest"). Desligado por padrao.
- Desfazer: `MaxDetail=0` e `ShaderNight=0`.

## Neblina mais distante e filtro anisotropico (10/12/2026)

- Neblina: `tools/lod_files.py --fog 2` (padrao) grava `time_of_day.xtbl` e `weather_time_of_day.xtbl` em
  `sr2fix_files\lod` com as distancias do meio e do fim da neblina a 2x da distancia ao inicio (ex.: dia, 55% de
  neblina a 330 m em vez de 150 m; fim 1630 m em vez de 800 m, no maximo 2000 m). `--fog 1` volta ao original;
  `[Draw] Tables=0` desliga toda a pasta.
- `[Draw] Anisotropy=16`: no desvio de `SetSamplerState` (o mesmo das sombras), quando o jogo pede MINFILTER
  LINEAR num estagio de pixel que nao e o mapa de sombras, usa ANISOTROPIC com MAXANISOTROPY 16 (limitado ao que a
  placa aceita). 0 = como o jogo.
- Medido em 5 pontos: FPS sem limite 134 -> 133 (1% low 56 -> 52, dentro do ruido); predios a 200-400 m com mais
  contraste. Comparacao: `reports/fog_aniso_compare.png`.

## Exe da GOG e 4 GB (11/12/2026)

- O fix funciona sem mudancas com o `SR2_pc.exe` da GOG (sha256 91890ded...c1a8e8, 12136448 bytes, sem a secao
  `.bind` do SteamStub). E a mesma build do da Steam (mesmo carimbo de data no PE): todos os padroes foram achados
  nos mesmos enderecos.
- O exe da GOG ja vem com Large Address Aware ligado (Characteristics 0x122), entao o jogo enxerga 4 GB sem
  alterarmos nenhum arquivo. Copia do original em `backups/gog/`.
- Para voltar ao exe da Steam: apague/renomeie o `SR2_pc.exe` da GOG e renomeie `SR2_pc.exe.steam` para
  `SR2_pc.exe` (sha256 e20156a0...79cfe8). `tools/laa.ps1 -Restore` recusa rodar sobre um exe sem `.bind`.
- Relatorio de memoria ([MemDiag]) mostra o total real do espaco (2048 ou 4096 MB) e alerta pelo espaco livre.
- Medido no passeio por 22 distritos: usado ate 1922 MB de 4096, livre 2174 MB, nenhum aviso de memoria do jogo.

## Cache dos pacotes entre sessoes (11/12/2026)

- `[Preload] CachedPackages=1`: quando o jogo abre um `.vpp_pc`, o fix tira `FILE_FLAG_NO_BUFFERING` (musica e
  audio; abrir sem cache apaga o cache do arquivo) e `FILE_FLAG_SEQUENTIAL_SCAN` (demais pacotes; paginas lidas
  assim ficam com prioridade baixa e, com a RAM cheia, o Windows as descarta primeiro). O pre-carregamento tambem
  deixou de usar o modo sequencial e o modo BACKGROUND. 0 = como o jogo.
- Medido: pre-carregamento na 2a sessao 6 s (antes 66-90 s, tudo relido do disco); pior travada ao trocar de
  distrito 82 ms com 11 ms de leitura (antes 500-970 ms com 170-380 ms de leitura).

## Laco de atraso do exe da GOG (11/12/2026)

- O exe da GOG difere do da Steam em 5 bytes de codigo: depois de cada `Present` (0xD20D5A) ele desvia para um laco
  vazio de 16.777.216 voltas (`mov ecx,0x1000000; nop; loop`) antes de seguir. Custa alguns ms por quadro na thread
  de desenho (FPS sem limite 106 contra 126 do exe da Steam no mesmo dia).
- Com `[Performance] RemoveGameSleep=1` o fix acha o laco por padrao de bytes e troca o contador por 1, so em
  memoria. No exe da Steam o padrao nao existe e nada e feito. Medido: 132 FPS de media no mesmo teste.
- O flag de 4 GB (LAA) nao muda o FPS (testado ligado e desligado).

## Menu principal sem o limite de ~30 FPS (11/12/2026)

- O menu principal tinha duas pausas fixas de 30 ms por quadro: no laco do menu (0x68C716) e no ramo do controle de
  quadro que dorme 30 ms quando o FPS fica entre 10 e 35 (0xD20E5C), o que prende o jogo em ~28-32 FPS.
- Com `[Performance] RemoveGameSleep=1` as duas passam pelo mesmo desvio da pausa depois do quadro e nao dormem; quem
  segura o ritmo e o `[FrameLimit]` (menu a 60 FPS). Sem o limitador o menu roda solto (milhares de FPS).
- O carregamento do save em si ja rodava a 380-480 FPS; nao havia limite de 30 nele.

## Ceu roxo no por do sol (11/12/2026)

- `tools/lod_files.py --sunset 0.5` (padrao): nos trechos Sunset e Dusk de `time_of_day.xtbl` e sunset/dusk de
  `weather_time_of_day.xtbl` (arquivos soltos em `sr2fix_files\lod`), as cores do ceu vao para rosa perto do horizonte e
  roxo no alto, mantendo o brilho; a cor da neblina pega metade disso. O resto do dia nao muda.
- E o "roxo so no por do sol" que faltava no `[Color]`, mas feito nas tabelas do proprio jogo, sem shader extra.
- Desfazer: rodar `lod_files.py <pasta do jogo> --sunset 0` (ou apagar `sr2fix_files\lod`).
- `[Draw] ShaderNight` testado as 23h: sem diferenca visivel e ~3% de FPS a menos; continua desligado.

## Icones A e X do controle nos menus (11/12/2026)

- No PC, `ui_ctrl_360_btn_a` e `ui_ctrl_360_btn_x` apontam para o desenho da tecla Enter (folha `ui_bms_10`), por isso
  o menu de pausa mostrava Enter no lugar do A. Os desenhos certos continuam na folha `ui_bms_01`, sem nome, ao lado
  de B e Y: A em (450, 290) e X em (346, 989), 34x34.
- `tools/button_icons.py <pasta do jogo>` gera `bitmap_sheets*.xtbl` em `sr2fix_files\icons` com as duas entradas
  movidas para `ui_bms_01`. So le os `.vpp_pc`; o jogo pega a copia solta pelo `[Files]`.
- Os menus do PC tambem usam os nomes `ui_ctrl_360_btn_a`/`_x` para a tecla Enter. Com teclado/mouse em uso o
  `[Prompts]` troca esses dois nomes de volta para `ui_ctrl_PC_key_enter`, para quem joga no teclado continuar vendo o Enter.
- Desfazer: `button_icons.py <pasta do jogo> --remove` (ou apagar `sr2fix_files\icons`).
