![Nioh Stutter Fix](assets/cover.png)

**English** | [Português](README.pt-BR.md) | [Como usar o mod (tutorial em português)](#como-usar-o-mod-tutorial-em-português)

# NiohStutterFix: up to 240 Hz

A mod for **Nioh: Complete Edition** (Steam, Windows) that reduces stutter when you move between areas and lets the game run above 60 fps at the correct speed, on monitors up to 240 Hz.

It is a single `dinput8.dll` placed next to the game. It changes the game in memory only: no game file is modified.

## What it does

- **Less traversal stutter.** Textures and geometry the game has already loaded are reused instead of being sent to the graphics card again, and the memory they need is prepared in advance.
- **High frame rates at the correct speed.** Game logic, animation, cloth, wind, menus, the camera and the kusarigama chain follow the real frame rate.
- **Automatic fps cap.** The mod reads your monitor's refresh rate and caps 5% below it, which keeps the game inside the G-Sync/FreeSync range. You can also set a fixed number.
- **Precise frame pacing.** Each finished frame is held until its exact time, right before it is sent to the screen.
- **Automatic G-Sync/FreeSync setup.** With variable refresh, v-sync is turned off. Without it, v-sync stays on to avoid tearing.
- **Less pop-in and sharper textures.** Objects are drawn at twice the distance, with 16x anisotropic filtering. Motion blur is off by default.

### Results

Measured on one high-end PC at 165 fps, where a frame should take 6.1 ms:

| Going back and forth through the same heavy area change | Earlier build of this mod | Current version |
|---|---|---|
| Slowest frame | 18 to 19 ms | 8.6 to 9.7 ms |
| Total delay per area change | about 33 ms | 3.1 to 4.5 ms |

Larger spikes are still expected during loading screens, on the first visit to an area and when you leave the game. Your results will depend on your PC.

## Installation

1. Close the game.
2. Download the latest package from the **Releases** page and extract it.
3. If the game folder already has a `dinput8.dll` or a `NiohStutterFix.ini`, make a backup.
4. Copy `dinput8.dll`, `NiohStutterFix.ini` and `NiohStutterFix_pool.txt` into the game folder, next to `nioh.exe`. For example: `C:\Program Files (x86)\Steam\steamapps\common\Nioh`.
5. Start the game from Steam. In the game's settings, keep the **60 fps** mode. The mod takes care of the rest.

**To uninstall**, delete those three files from the game folder.

## Requirements

- The current Steam version of Nioh: Complete Edition. Other versions of the executable are not supported.
- Windows 10 or 11, 64-bit.
- For more than 60 fps: a monitor above 60 Hz.
- Free RAM and video memory. The mod keeps buffers and textures ready, using up to 1/6 of the video memory (1/3 on cards with 24 GB or more).

If you use another fps limiter, such as RivaTuner, Special K or the one in the graphics driver, turn it off so the two don't compete.

## Frame rate cap

Edit `FpsCap` in `NiohStutterFix.ini`. You can change it while the game is running: save the file and wait a second or two.

| Value | Result |
|---|---|
| `FpsCap=auto` | 5% below the monitor's refresh rate (default) |
| `FpsCap=120` | Fixed cap at that number |
| `FpsCap=0` | No cap |

With `auto`:

| Monitor | Cap |
|---|---|
| 120 Hz | 114 fps |
| 144 Hz | 136 fps |
| 165 Hz | 156 fps |
| 240 Hz | 228 fps |

The percentage is set by `FpsCapBelowHz`. If your PC can't hold the automatic cap in heavy scenes, a lower fixed cap gives a steadier result.

## Main settings

| Option | Default | Purpose |
|---|---|---|
| `[Fps120] Enable` | 1 | 1 = high frame rate; 0 = the original 60 fps |
| `[Fps120] CameraSpeed` | 1.00 | Camera turning speed (1.00 = same as at 60 fps) |
| `[Fps120] MotionBlurScale` | 0 | 0 = no motion blur; 1 = original |
| `[Fps120] Hotkeys` | 1 | 0 = turns off all the mod's hotkeys |
| `[Display] NoVSync` | auto | auto = detects G-Sync/FreeSync; 1 = v-sync always off; 0 = always on |
| `[Quality] CullDistanceScale` | 2 | Object draw distance. If it is too heavy, try 1.5 or 1 |
| `[Quality] TextureLodBias` | -0.5 | Sharpness of distant textures (0 = original) |
| `[Quality] Anisotropic` | 16 | Anisotropic filtering (0 = the game's own) |
| `[D3D] TextureReuse` | 1 | Reuses textures that are already on the graphics card |
| `[General] Log` | 0 | 1 = writes `NiohStutterFix.log`, useful when reporting a problem |

For the original 60 fps with the stutter fixes, use `config/NiohStutterFix_60fps.ini` and rename it to `NiohStutterFix.ini`.

## Hotkeys

Each key saves its choice to the ini file.

| Key | Function |
|---|---|
| F5 | Logic lock: 2 beeps = on (recommended), 1 beep = off |
| F7 | Motion blur: 1 beep = original, 2 = half, 3 = off |
| F9 | Manual speed correction. The default is `SpeedCorrection=auto`, so you shouldn't need it |
| F10 | Cloth: 2 beeps = every frame (recommended) |

F8 and F11 are for testing. If you press one by accident, restore the original `NiohStutterFix.ini`.

## Other mods

- **ReShade** works normally.
- **Mods that ship their own `dinput8.dll`:** don't overwrite this one. Rename the other file (for example `OtherMod.dll`) and place it in a `DLLMods` folder inside the game folder. This mod loads it.
- **ASI mods:** copy only the `.asi` and `.ini` files. They are loaded from the game folder, `scripts` and `plugins`.
- **SCSKiller, 3DMigoto and other mods that replace Direct3D** (`d3d11.dll` or `dxgi.dll`) bring the stutter back, so they are moved to the `_d3d_bloqueados` folder when the game starts. To allow them, set `BlockD3DMods=0` and move the file back.

## Reporting a problem

Set `Log=1`, play until the problem happens, close the game and open an issue with `NiohStutterFix.log`, your graphics card and your monitor's refresh rate. The log contains the game's folder path, so check it before posting.

## Como usar o mod (tutorial em português)

### Instalação

1. Feche o jogo.
2. Baixe o pacote mais recente na página [Releases](https://github.com/Vevo999/NiohStutterFix/releases/latest) e extraia.
3. Se a pasta do jogo já tiver um `dinput8.dll` ou um `NiohStutterFix.ini`, faça uma cópia de segurança.
4. Copie `dinput8.dll`, `NiohStutterFix.ini` e `NiohStutterFix_pool.txt` para a pasta do jogo, ao lado do `nioh.exe`. Por exemplo: `C:\Program Files (x86)\Steam\steamapps\common\Nioh`.
5. Abra o jogo pela Steam. Nas configurações do jogo, deixe o modo de **60 fps**. O mod cuida do resto.

**Para desinstalar**, apague esses três arquivos da pasta do jogo.

### Requisitos

- A versão atual de Nioh: Complete Edition na Steam. Outras versões do executável não são suportadas.
- Windows 10 ou 11, 64 bits.
- Para passar de 60 fps: um monitor acima de 60 Hz.
- RAM e memória de vídeo livres. O mod deixa buffers e texturas prontos, usando até 1/6 da memória de vídeo (1/3 em placas com 24 GB ou mais).

Se você usa outro limitador de fps, como o RivaTuner, o Special K ou o do driver da placa de vídeo, desligue-o para os dois não brigarem.

### Limite de fps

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

### Configurações principais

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

### Teclas

Cada tecla grava a escolha no arquivo ini.

| Tecla | Função |
|---|---|
| F5 | Trava de lógica: 2 bips = ligada (recomendado), 1 bip = desligada |
| F7 | Motion blur: 1 bip = original, 2 = metade, 3 = desligado |
| F9 | Correção manual de velocidade. O padrão é `SpeedCorrection=auto`, então não deve ser necessária |
| F10 | Roupa: 2 bips = em todo frame (recomendado) |

F8 e F11 são para testes. Se apertar uma delas sem querer, restaure o `NiohStutterFix.ini` original.

### Outros mods

- **ReShade** funciona normalmente.
- **Mods que trazem o próprio `dinput8.dll`:** não substitua o deste mod. Renomeie o outro arquivo (por exemplo, `OutroMod.dll`) e coloque-o em uma pasta `DLLMods` dentro da pasta do jogo. Este mod carrega ele.
- **Mods ASI:** copie só os arquivos `.asi` e `.ini`. Eles são carregados da pasta do jogo, de `scripts` e de `plugins`.
- **SCSKiller, 3DMigoto e outros mods que trocam o Direct3D** (`d3d11.dll` ou `dxgi.dll`) trazem os engasgos de volta, por isso são movidos para a pasta `_d3d_bloqueados` quando o jogo abre. Para permitir, use `BlockD3DMods=0` e devolva o arquivo.

### Relatar um problema

Use `Log=1`, jogue até o problema aparecer, feche o jogo e abra uma issue com o `NiohStutterFix.log`, a sua placa de vídeo e os Hz do monitor. O log contém o caminho da pasta do jogo, então confira antes de publicar.

## KatanaEngine tutorial

The [KatanaEngine tutorial](docs/KatanaEngine/README.md) (in Portuguese) explains how this mod was made and how to apply the method to other DirectX 11 games on the same engine. It includes a starter DLL that only measures stutter.

## Building from source

You need the Visual Studio 2022 Build Tools with the C++ workload (x64).

1. Run `src\build.bat`.
2. The result is `build\dinput8.dll`.
3. Copy it into the game folder with `config\NiohStutterFix.ini` and `config\NiohStutterFix_pool.txt`.

The comments in the source code are in Portuguese.

## License

MIT (see [LICENSE](LICENSE)). The files in `src/nioh1fix/` keep their own MIT license (see [THIRD_PARTY_LICENSES.txt](THIRD_PARTY_LICENSES.txt)).

This is an unofficial fan project with no ties to Koei Tecmo or Team Ninja. No game files are included.
