![Nioh Stutter Fix](assets/cover.png)

[English](README.md) | **Português**

# NiohStutterFix: até 240 Hz

Um mod para **Nioh: Complete Edition** (Steam, Windows) que reduz os engasgos ao passar de uma área para outra e deixa o jogo rodar acima de 60 fps na velocidade certa, em monitores de até 240 Hz.

Os arquivos ficam ao lado do jogo e só o alteram na memória: nenhum arquivo do jogo é modificado.

## Download (v1.7)

| Seu monitor | Arquivo |
|---|---|
| Ultrawide (21:9, 32:9 e outros mais largos que 16:9) | **[Baixar a versão ultrawide](https://github.com/Vevo999/NiohStutterFix/releases/download/v1.7/NiohStutterFix_v1.7_ultrawide.zip)** |
| 16:9 (1920x1080, 2560x1440, 3840x2160) | **[Baixar a versão 16:9](https://github.com/Vevo999/NiohStutterFix/releases/download/v1.7/NiohStutterFix_v1.7_16-9.zip)** |

Depois siga a [instalação](#instalação). O que mudou: [notas da versão](https://github.com/Vevo999/NiohStutterFix/releases/tag/v1.7).

## O que ele faz

- **Menos engasgos nas trocas de área.** Texturas e geometria que o jogo já carregou são reaproveitadas, em vez de enviadas de novo para a placa de vídeo, e a memória necessária é preparada antes.
- **Fps alto na velocidade certa.** A lógica do jogo, as animações, a roupa, o vento, os menus, a câmera e a corrente da kusarigama acompanham o fps real.
- **Limite de fps com o RivaTuner.** Desde a v1.6 o mod não trava mais o fps. Defina o limite que quiser no RivaTuner Statistics Server (veja Limite de fps).
- **Ajuste automático para G-Sync/FreeSync.** Com taxa de atualização variável, o v-sync é desligado. Sem ela, o v-sync fica ligado para evitar tearing.
- **Ultrawide automático.** Em monitores mais largos que 16:9 (21:9, 32:9 e outros), o mod detecta a resolução, abre a visão dos lados e não estica os vídeos. Em 16:9 nada muda.
- **HDR e extras visuais, de Pumbo.** O pacote inclui o Luma Framework, de Pumbo: HDR, bloom mais fraco, FXAA e cores melhores. Uma opção desliga tudo (veja Luma).
- **Menos pop-in e texturas mais nítidas.** Os objetos aparecem com o dobro da distância, com filtro anisotrópico de 16x. O motion blur vem desligado.

### Resultados

Medidos em um único PC potente, a 165 fps, em que cada frame deveria levar 6,1 ms:

| Indo e voltando pela mesma troca de área pesada | Versão anterior deste mod | Versão atual |
|---|---|---|
| Frame mais lento | 18 a 19 ms | 8,6 a 9,7 ms |
| Atraso total por troca de área | cerca de 33 ms | 3,1 a 4,5 ms |

Picos maiores ainda são esperados nas telas de carregamento, na primeira visita a uma área e ao sair do jogo. O resultado depende do seu PC.

## Instalação

1. Feche o jogo.
2. Baixe o pacote do seu monitor e extraia: [**ultrawide**](https://github.com/Vevo999/NiohStutterFix/releases/download/v1.7/NiohStutterFix_v1.7_ultrawide.zip) (21:9, 32:9 e outros mais largos que 16:9) ou [**16-9**](https://github.com/Vevo999/NiohStutterFix/releases/download/v1.7/NiohStutterFix_v1.7_16-9.zip). Eles só diferem na opção `[Ultrawide] Enable`.
3. Se a pasta do jogo já tiver um `dinput8.dll`, um `dxgi.dll` (ReShade) ou um `NiohStutterFix.ini`, faça uma cópia de segurança.
4. Copie **tudo** o que está no pacote para a pasta do jogo, ao lado do `nioh.exe` (`dinput8.dll`, `dxgi.dll`, `Luma-Nioh.addon`, os arquivos ini e txt e as pastas `Luma` e `Licenses`). Por exemplo: `C:\Program Files (x86)\Steam\steamapps\common\Nioh`.
5. Abra o jogo pela Steam. Nas configurações do jogo, deixe o modo de **60 fps**. O mod cuida do resto.

**Para desinstalar**, apague esses arquivos e pastas da pasta do jogo, e também `ReShade.ini`, `ReShade.log`, `ReShadePreset_Luma.ini` e `Luma-Nioh.addon.off`, se existirem. Se você tinha o seu ReShade, devolva o seu `dxgi.dll` e o seu `ReShade.ini`.

## Requisitos

- A versão atual de Nioh: Complete Edition na Steam. Outras versões do executável não são suportadas.
- Windows 10 ou 11, 64 bits.
- Para passar de 60 fps: um monitor acima de 60 Hz.
- RAM e memória de vídeo livres. O mod deixa buffers e texturas prontos, usando até 1/6 da memória de vídeo (1/3 em placas com 24 GB ou mais).

Você precisa de um limitador de fps. O recomendado é o RivaTuner Statistics Server (veja abaixo).

## Limite de fps (RivaTuner)

Desde a v1.6 o mod não trava o fps. Sem um limitador, o jogo pode passar de 400 fps, o que gasta energia à toa e pode fazer a roupa atravessar o corpo. Use o **RivaTuner Statistics Server** (RTSS), que vem com o MSI Afterburner e também pode ser baixado sozinho:

1. Abra o RTSS, clique em **Add** e escolha o `nioh.exe` na pasta do jogo. (O perfil **Global** também funciona, mas limita todos os jogos.)
2. Com o perfil do `nioh.exe` selecionado, digite o fps que você quer em **Framerate limit** e aperte Enter.
3. Deixe o RTSS aberto enquanto joga. Nas configurações do jogo, continue com o modo de **60 fps**, como antes.

Com G-Sync/FreeSync, coloque o limite uns 5% abaixo dos Hz do monitor, para o jogo ficar dentro da faixa da taxa variável:

| Monitor | Limite no RTSS |
|---|---|
| 120 Hz | 114 fps |
| 144 Hz | 136 fps |
| 165 Hz | 156 fps |
| 240 Hz | 228 fps |

Sem taxa variável, use os Hz do monitor. Se o seu PC não segurar o limite nas cenas pesadas, um limite mais baixo dá um resultado mais estável. Não passe de 240 fps: a roupa só foi testada até aí.

O `FpsCap` do `NiohStutterFix.ini` é ignorado no modo de fps alto. O ini de 60 fps (`NiohStutterFix_60fps.ini`) continua travando o jogo em 60 fps, sem precisar de limitador.

## Ultrawide

Não precisa configurar nada: o mod lê a resolução atual do monitor quando o jogo abre. No launcher do jogo, qualquer resolução serve, porque todas viram a do monitor. A opção de qualidade de renderização continua valendo.

- O jogo mostra mais dos lados e mantém o enquadramento vertical.
- A HUD (vida, itens, bússola e armas) vai para as bordas da tela. Os menus ficam no centro. `HudCorners=0` mantém a HUD na área 16:9.
- As cutscenes renderizadas pelo jogo ocupam a tela toda. Os vídeos gravados são 16:9, então ficam centralizados, com faixas pretas dos lados.
- O mod Nioh Any Aspect Ratio (`Nioh_ARFix.asi`) não é carregado enquanto isto está ativo, porque os dois mudam as mesmas coisas.

## Luma: HDR e extras visuais

O pacote inclui o [Luma Framework](https://github.com/Filoppi/Luma-Framework), de **Pumbo (Filippo Tarpini)**, sem nenhuma mudança nos arquivos dele. Ele muda o visual do jogo de propósito:

- HDR, quando o HDR do Windows está ligado, com cores e tons refeitos, também nos vídeos.
- Bloom mais fraco, e sem esticar um dos tipos de bloom em ultrawide.
- FXAA (o jogo não tem antisserrilhado) e uma opção para tirar a vinheta.

Sem HDR, o Luma foi feito para manter a imagem em SDR e aplicar as outras mudanças. Isso ainda não foi testado em um monitor sem HDR; se algo ficar estranho, desligue o Luma.

**Para desligar**, use `[Luma] Enable=0` no `NiohStutterFix.ini` e reabra o jogo: o visual volta a ser o original. Para ajustar cada item, aperte **Home** no jogo e abra a aba do Luma.

Com o Luma ligado, os efeitos do ReShade que você já usava ficam de lado (`ReShadePreset_Luma.ini`), porque foram feitos para a imagem sem HDR. Eles voltam quando o Luma é desligado.

O Luma tem licença própria, só para uso não comercial (veja `Licenses/Luma_LICENSE.md`).

## Configurações principais

| Opção | Padrão | Para que serve |
|---|---|---|
| `[Fps120] Enable` | 1 | 1 = fps alto; 0 = os 60 fps originais |
| `[Fps120] CameraSpeed` | 1.00 | Velocidade do giro da câmera (1.00 = igual a 60 fps) |
| `[Fps120] MotionBlurScale` | 0 | 0 = sem motion blur; 1 = original |
| `[Fps120] Hotkeys` | 1 | 0 = desliga todas as teclas do mod |
| `[Display] NoVSync` | auto | auto = detecta G-Sync/FreeSync; 1 = v-sync sempre desligado; 0 = sempre ligado |
| `[Display] Borderless` | auto | Janela sem bordas em tela inteira. auto = quando o launcher está em BORDER LESS; 1 = sempre; 0 = desligado |
| `[Quality] CullDistanceScale` | 2 | Distância em que os objetos aparecem. Se pesar, tente 1.5 ou 1 |
| `[Quality] TextureLodBias` | -0.5 | Nitidez das texturas distantes (0 = original) |
| `[Quality] Anisotropic` | 16 | Filtro anisotrópico (0 = o do jogo) |
| `[D3D] TextureReuse` | 1 | Reaproveita texturas que já estão na placa de vídeo |
| `[Ultrawide] Enable` | 1 | 1 = automático em monitores mais largos que 16:9; 0 = desligado |
| `[Ultrawide] FovMultiplier` | 1.0 | Campo de visão extra em ultrawide (1.1 = 10% mais aberto) |
| `[Ultrawide] HudCorners` | 1.0 | 1 = HUD nas bordas da tela em ultrawide; 0 = na área 16:9 |
| `[Luma] Enable` | 1 | 1 = HDR e extras visuais de Pumbo; 0 = visual original |
| `[General] Log` | 0 | 1 = grava o `NiohStutterFix.log`, útil para relatar um problema |

Para jogar nos 60 fps originais com as correções de engasgo, use `config/NiohStutterFix_60fps.ini` e renomeie para `NiohStutterFix.ini`.

## Teclas

Cada tecla grava a escolha no arquivo ini.

| Tecla | Função |
|---|---|
| F7 | Motion blur: 1 bip = original, 2 = metade, 3 = desligado |
| F10 | Roupa: 2 bips = em todo frame (recomendado) |

Desde a v1.5.2, F5, F8, F9 e F11 não fazem nada no jogo normal. Elas mudavam a velocidade do jogo se apertadas sem querer.

## Outros mods

- **ReShade** funciona normalmente. O pacote traz o ReShade 6.9.1 que acompanha o Luma. Os seus efeitos ficam desligados enquanto o Luma está ligado.
- **Mods que trazem o próprio `dinput8.dll`:** não substitua o deste mod. Renomeie o outro arquivo (por exemplo, `OutroMod.dll`) e coloque-o em uma pasta `DLLMods` dentro da pasta do jogo. Este mod carrega ele.
- **Mods ASI:** copie só os arquivos `.asi` e `.ini`. Eles são carregados da pasta do jogo, de `scripts` e de `plugins`.
- **SCSKiller, 3DMigoto e outros mods que trocam o Direct3D** (`d3d11.dll` ou `dxgi.dll`) trazem os engasgos de volta, por isso são movidos para a pasta `_d3d_bloqueados` quando o jogo abre. Para permitir, use `BlockD3DMods=0` e devolva o arquivo.

## Relatar um problema

Use `Log=1`, jogue até o problema aparecer, feche o jogo e abra uma issue com o `NiohStutterFix.log`, a sua placa de vídeo e os Hz do monitor. O log contém o caminho da pasta do jogo, então confira antes de publicar.

## Tutorial KatanaEngine

O [tutorial KatanaEngine](docs/KatanaEngine/README.md) explica como este mod foi feito e como aplicar o método em outros jogos DirectX 11 da mesma engine. Ele traz um modelo de DLL que só mede os engasgos, para começar um projeto novo.

## Compilar a partir do código

É preciso ter o Visual Studio 2022 Build Tools com a carga de trabalho de C++ (x64).

1. Rode `src\build.bat`.
2. O resultado é `build\dinput8.dll`.
3. Copie-o para a pasta do jogo, junto com `config\NiohStutterFix.ini` e `config\NiohStutterFix_pool.txt`.

## Licença

MIT (veja [LICENSE](LICENSE)). Os arquivos em `src/nioh1fix/` mantêm a própria licença MIT, e o Luma (de Pumbo) e o ReShade (de crosire), incluídos nos releases, mantêm as deles (veja [THIRD_PARTY_LICENSES.txt](THIRD_PARTY_LICENSES.txt)).

Este é um projeto de fã, não oficial, sem ligação com a Koei Tecmo ou a Team Ninja. Nenhum arquivo do jogo está incluído.
