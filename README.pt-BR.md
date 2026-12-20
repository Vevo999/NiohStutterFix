![Nioh Stutter Fix](assets/cover.png)

[English](README.md) | **Português** | [Tutorial KatanaEngine](docs/KatanaEngine/README.md)

# NiohStutterFix: até 240 Hz

Um mod para **Nioh: Complete Edition** (Steam, Windows) que reduz os engasgos ao passar de uma área para outra e deixa o jogo rodar acima de 60 fps na velocidade certa, em monitores de até 240 Hz.

É um único `dinput8.dll`, colocado ao lado do jogo. Ele só altera o jogo na memória: nenhum arquivo do jogo é modificado.

## O que ele faz

- **Menos engasgos nas trocas de área.** Texturas e geometria que o jogo já carregou são reaproveitadas, em vez de enviadas de novo para a placa de vídeo, e a memória necessária é preparada antes.
- **Fps alto na velocidade certa.** A lógica do jogo, as animações, a roupa, o vento, os menus, a câmera e a corrente da kusarigama acompanham o fps real.
- **Limite de fps automático.** O mod lê os Hz do monitor e trava 5% abaixo, o que mantém o jogo dentro da faixa do G-Sync/FreeSync. Você também pode definir um número fixo.
- **Ritmo de frames preciso.** Cada frame pronto espera a hora exata, logo antes de ir para a tela.
- **Ajuste automático para G-Sync/FreeSync.** Com taxa de atualização variável, o v-sync é desligado. Sem ela, o v-sync fica ligado para evitar tearing.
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
2. Baixe o pacote mais recente na página **Releases** e extraia.
3. Se a pasta do jogo já tiver um `dinput8.dll` ou um `NiohStutterFix.ini`, faça uma cópia de segurança.
4. Copie `dinput8.dll`, `NiohStutterFix.ini` e `NiohStutterFix_pool.txt` para a pasta do jogo, ao lado do `nioh.exe`. Por exemplo: `C:\Program Files (x86)\Steam\steamapps\common\Nioh`.
5. Abra o jogo pela Steam. Nas configurações do jogo, deixe o modo de **60 fps**. O mod cuida do resto.

**Para desinstalar**, apague esses três arquivos da pasta do jogo.

## Requisitos

- A versão atual de Nioh: Complete Edition na Steam. Outras versões do executável não são suportadas.
- Windows 10 ou 11, 64 bits.
- Para passar de 60 fps: um monitor acima de 60 Hz.
- RAM e memória de vídeo livres. O mod deixa buffers e texturas prontos, usando até 1/6 da memória de vídeo (1/3 em placas com 24 GB ou mais).

Se você usa outro limitador de fps, como o RivaTuner, o Special K ou o do driver da placa de vídeo, desligue-o para os dois não brigarem.

## Limite de fps

Edite `FpsCap` no `NiohStutterFix.ini`. Dá para trocar com o jogo aberto: salve o arquivo e espere um ou dois segundos.

| Valor | Resultado |
|---|---|
| `FpsCap=auto` | 5% abaixo dos Hz do monitor (padrão) |
| `FpsCap=120` | Trava fixa nesse número |
| `FpsCap=0` | Sem limite |

Com `auto`:

| Monitor | Limite |
|---|---|
| 120 Hz | 114 fps |
| 144 Hz | 136 fps |
| 165 Hz | 156 fps |
| 240 Hz | 228 fps |

A porcentagem fica em `FpsCapBelowHz`. Se o seu PC não segurar o limite automático nas cenas pesadas, uma trava fixa mais baixa dá um resultado mais estável.

## Configurações principais

| Opção | Padrão | Para que serve |
|---|---|---|
| `[Fps120] Enable` | 1 | 1 = fps alto; 0 = os 60 fps originais |
| `[Fps120] CameraSpeed` | 1.00 | Velocidade do giro da câmera (1.00 = igual a 60 fps) |
| `[Fps120] MotionBlurScale` | 0 | 0 = sem motion blur; 1 = original |
| `[Fps120] Hotkeys` | 1 | 0 = desliga todas as teclas do mod |
| `[Display] NoVSync` | auto | auto = detecta G-Sync/FreeSync; 1 = v-sync sempre desligado; 0 = sempre ligado |
| `[Quality] CullDistanceScale` | 2 | Distância em que os objetos aparecem. Se pesar, tente 1.5 ou 1 |
| `[Quality] TextureLodBias` | -0.5 | Nitidez das texturas distantes (0 = original) |
| `[Quality] Anisotropic` | 16 | Filtro anisotrópico (0 = o do jogo) |
| `[D3D] TextureReuse` | 1 | Reaproveita texturas que já estão na placa de vídeo |
| `[General] Log` | 0 | 1 = grava o `NiohStutterFix.log`, útil para relatar um problema |

Para jogar nos 60 fps originais com as correções de engasgo, use `config/NiohStutterFix_60fps.ini` e renomeie para `NiohStutterFix.ini`.

## Teclas

Cada tecla grava a escolha no arquivo ini.

| Tecla | Função |
|---|---|
| F5 | Trava de lógica: 2 bips = ligada (recomendado), 1 bip = desligada |
| F7 | Motion blur: 1 bip = original, 2 = metade, 3 = desligado |
| F9 | Correção manual de velocidade. O padrão é `SpeedCorrection=auto`, então não deve ser necessária |
| F10 | Roupa: 2 bips = em todo frame (recomendado) |

F8 e F11 são para testes. Se apertar uma delas sem querer, restaure o `NiohStutterFix.ini` original.

## Outros mods

- **ReShade** funciona normalmente.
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

MIT (veja [LICENSE](LICENSE)). Os arquivos em `src/nioh1fix/` mantêm a própria licença MIT (veja [THIRD_PARTY_LICENSES.txt](THIRD_PARTY_LICENSES.txt)).

Este é um projeto de fã, não oficial, sem ligação com a Koei Tecmo ou a Team Ninja. Nenhum arquivo do jogo está incluído.
