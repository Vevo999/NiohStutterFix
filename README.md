![Nioh Stutter Fix](assets/cover.png)

**English** | [Português](README.pt-BR.md) | [Como usar o mod (tutorial em português)](#como-usar-o-mod-tutorial-em-português)

# NiohStutterFix: up to 240 Hz

A mod for **Nioh: Complete Edition** (Steam, Windows) that reduces stutter when you move between areas and lets the game run above 60 fps at the correct speed, on monitors up to 240 Hz.

The files go next to the game and change it in memory only: no game file is modified.

## Download (v1.7)

| Your monitor | File |
|---|---|
| Ultrawide (21:9, 32:9 and others wider than 16:9) | **[Download the ultrawide version](https://github.com/Vevo999/NiohStutterFix/releases/download/v1.7/NiohStutterFix_v1.7_ultrawide.zip)** |
| 16:9 (1920x1080, 2560x1440, 3840x2160) | **[Download the 16:9 version](https://github.com/Vevo999/NiohStutterFix/releases/download/v1.7/NiohStutterFix_v1.7_16-9.zip)** |

Then follow the [installation steps](#installation). What changed: [release notes](https://github.com/Vevo999/NiohStutterFix/releases/tag/v1.7).

## What it does

- **Less traversal stutter.** Textures and geometry the game has already loaded are reused instead of being sent to the graphics card again, and the memory they need is prepared in advance.
- **High frame rates at the correct speed.** Game logic, animation, cloth, wind, menus, the camera and the kusarigama chain follow the real frame rate.
- **Frame rate cap with RivaTuner.** Since v1.6 the mod no longer caps the fps itself. Set the limit you want in RivaTuner Statistics Server (see [Frame rate cap](#frame-rate-cap-rivatuner)).
- **Automatic G-Sync/FreeSync setup.** With variable refresh, v-sync is turned off. Without it, v-sync stays on to avoid tearing.
- **Automatic ultrawide support.** On monitors wider than 16:9 (21:9, 32:9 and others), the mod detects the resolution, widens the view at the sides and keeps the videos undistorted. Nothing changes at 16:9.
- **HDR and visual extras, by Pumbo.** The package includes Pumbo's Luma Framework: HDR, weaker bloom, FXAA and better color. One setting turns it off (see [Luma](#luma-hdr-and-visual-extras)).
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
2. Download the package for your monitor and extract it: [**ultrawide**](https://github.com/Vevo999/NiohStutterFix/releases/download/v1.7/NiohStutterFix_v1.7_ultrawide.zip) (21:9, 32:9 and others wider than 16:9) or [**16-9**](https://github.com/Vevo999/NiohStutterFix/releases/download/v1.7/NiohStutterFix_v1.7_16-9.zip). They differ only in the `[Ultrawide] Enable` setting.
3. If the game folder already has a `dinput8.dll`, a `dxgi.dll` (ReShade) or a `NiohStutterFix.ini`, make a backup.
4. Copy **everything** in the package into the game folder, next to `nioh.exe` (`dinput8.dll`, `dxgi.dll`, `Luma-Nioh.addon`, the ini and txt files and the `Luma` and `Licenses` folders). For example: `C:\Program Files (x86)\Steam\steamapps\common\Nioh`.
5. Start the game from Steam. In the game's settings, keep the **60 fps** mode. The mod takes care of the rest.

**To uninstall**, delete those files and folders from the game folder, plus `ReShade.ini`, `ReShade.log`, `ReShadePreset_Luma.ini` and any `Luma-Nioh.addon.off`. If you had your own ReShade, put your `dxgi.dll` and `ReShade.ini` back.

## Requirements

- The current Steam version of Nioh: Complete Edition. Other versions of the executable are not supported.
- Windows 10 or 11, 64-bit.
- For more than 60 fps: a monitor above 60 Hz.
- Free RAM and video memory. The mod keeps buffers and textures ready, using up to 1/6 of the video memory (1/3 on cards with 24 GB or more).

You need a frame rate limiter. RivaTuner Statistics Server is the recommended one (see below).

## Frame rate cap (RivaTuner)

Since v1.6 the mod does not cap the frame rate. Without a limiter the game can go above 400 fps, which wastes power and can make the cloth go through the body. Use **RivaTuner Statistics Server** (RTSS), which comes with MSI Afterburner and can also be downloaded on its own:

1. Open RTSS and click **Add**, then pick `nioh.exe` in the game folder. (The **Global** profile also works, but it limits every game.)
2. With the `nioh.exe` profile selected, type the fps you want in **Framerate limit** and press Enter.
3. Keep RTSS running while you play. In the game's own settings, keep the **60 fps** mode, as before.

With G-Sync/FreeSync, set the limit about 5% below the monitor's refresh rate, so the game stays inside the variable refresh range:

| Monitor | Limit in RTSS |
|---|---|
| 120 Hz | 114 fps |
| 144 Hz | 136 fps |
| 165 Hz | 156 fps |
| 240 Hz | 228 fps |

Without variable refresh, use the monitor's refresh rate. If your PC can't hold the limit in heavy scenes, a lower one gives a steadier result. Don't go above 240 fps: the cloth was only tested up to there.

`FpsCap` in `NiohStutterFix.ini` is ignored in high frame rate mode. The 60 fps ini (`NiohStutterFix_60fps.ini`) still keeps the game at 60 fps, with no limiter needed.

## Ultrawide

There is nothing to set up: the mod reads the monitor's current resolution when the game starts. In the game's launcher, any resolution works, because all of them become the monitor's. The render quality option still applies.

- The game shows more at the sides and keeps its vertical framing.
- The HUD (life, items, compass and weapons) moves to the edges of the screen. Menus stay centered. `HudCorners=0` keeps the HUD in the 16:9 area.
- Cutscenes rendered by the game fill the screen. Pre-recorded videos are 16:9, so they stay centered with black bars at the sides.
- The Nioh Any Aspect Ratio mod (`Nioh_ARFix.asi`) is not loaded while this is active, because both change the same things.

## Luma: HDR and visual extras

The package includes Pumbo's (Filippo Tarpini) [Luma Framework](https://github.com/Filoppi/Luma-Framework), with its files unchanged. It changes the look of the game on purpose:

- HDR, when Windows HDR is on, with reworked color and tonemapping, videos included.
- Weaker bloom, and one bloom type no longer stretched in ultrawide.
- FXAA (the game has no anti-aliasing) and an option to remove the vignette.

Without HDR, Luma is meant to keep the image in SDR and still apply the other changes. This has not been tested yet on a monitor without HDR; if something looks wrong, turn Luma off.

**To turn it off**, set `[Luma] Enable=0` in `NiohStutterFix.ini` and restart the game: the original look is back. To adjust each item, press **Home** in the game and open the Luma tab.

While Luma is on, the ReShade effects you already used are set aside (`ReShadePreset_Luma.ini`), because they were made for the non-HDR image. They come back when Luma is turned off.

Luma has its own license, for non-commercial use only (see `Licenses/Luma_LICENSE.md`).

## Main settings

| Option | Default | Purpose |
|---|---|---|
| `[Fps120] Enable` | 1 | 1 = high frame rate; 0 = the original 60 fps |
| `[Fps120] CameraSpeed` | 1.00 | Camera turning speed (1.00 = same as at 60 fps) |
| `[Fps120] MotionBlurScale` | 0 | 0 = no motion blur; 1 = original |
| `[Fps120] Hotkeys` | 1 | 0 = turns off all the mod's hotkeys |
| `[Display] NoVSync` | auto | auto = detects G-Sync/FreeSync; 1 = v-sync always off; 0 = always on |
| `[Display] Borderless` | auto | Borderless fullscreen window. auto = when the launcher is set to BORDER LESS; 1 = always; 0 = off |
| `[Quality] CullDistanceScale` | 2 | Object draw distance. If it is too heavy, try 1.5 or 1 |
| `[Quality] TextureLodBias` | -0.5 | Sharpness of distant textures (0 = original) |
| `[Quality] Anisotropic` | 16 | Anisotropic filtering (0 = the game's own) |
| `[D3D] TextureReuse` | 1 | Reuses textures that are already on the graphics card |
| `[Ultrawide] Enable` | 1 | 1 = automatic on monitors wider than 16:9; 0 = off |
| `[Ultrawide] FovMultiplier` | 1.0 | Extra field of view on ultrawide (1.1 = 10% wider) |
| `[Ultrawide] HudCorners` | 1.0 | 1 = HUD at the screen edges on ultrawide; 0 = in the 16:9 area |
| `[Luma] Enable` | 1 | 1 = HDR and visual extras by Pumbo; 0 = the original look |
| `[General] Log` | 0 | 1 = writes `NiohStutterFix.log`, useful when reporting a problem |

For the original 60 fps with the stutter fixes, use `config/NiohStutterFix_60fps.ini` and rename it to `NiohStutterFix.ini`.

## Hotkeys

Each key saves its choice to the ini file.

| Key | Function |
|---|---|
| F7 | Motion blur: 1 beep = original, 2 = half, 3 = off |
| F10 | Cloth: 2 beeps = every frame (recommended) |

Since v1.5.2, F5, F8, F9 and F11 do nothing during normal play. They changed the game speed if pressed by accident.

## Other mods

- **ReShade** works normally. The package comes with the ReShade 6.9.1 build that Luma ships with. Your own effects stay off while Luma is on.
- **Mods that ship their own `dinput8.dll`:** don't overwrite this one. Rename the other file (for example `OtherMod.dll`) and place it in a `DLLMods` folder inside the game folder. This mod loads it.
- **ASI mods:** copy only the `.asi` and `.ini` files. They are loaded from the game folder, `scripts` and `plugins`.
- **SCSKiller, 3DMigoto and other mods that replace Direct3D** (`d3d11.dll` or `dxgi.dll`) bring the stutter back, so they are moved to the `_d3d_bloqueados` folder when the game starts. To allow them, set `BlockD3DMods=0` and move the file back.

## Reporting a problem

Set `Log=1`, play until the problem happens, close the game and open an issue with `NiohStutterFix.log`, your graphics card and your monitor's refresh rate. The log contains the game's folder path, so check it before posting.

## Como usar o mod (tutorial em português)

### Instalação

1. Feche o jogo.
2. Baixe o pacote do seu monitor e extraia: [**ultrawide**](https://github.com/Vevo999/NiohStutterFix/releases/download/v1.7/NiohStutterFix_v1.7_ultrawide.zip) (21:9, 32:9 e outros mais largos que 16:9) ou [**16-9**](https://github.com/Vevo999/NiohStutterFix/releases/download/v1.7/NiohStutterFix_v1.7_16-9.zip). Eles só diferem na opção `[Ultrawide] Enable`.
3. Se a pasta do jogo já tiver um `dinput8.dll`, um `dxgi.dll` (ReShade) ou um `NiohStutterFix.ini`, faça uma cópia de segurança.
4. Copie **tudo** o que está no pacote para a pasta do jogo, ao lado do `nioh.exe` (`dinput8.dll`, `dxgi.dll`, `Luma-Nioh.addon`, os arquivos ini e txt e as pastas `Luma` e `Licenses`). Por exemplo: `C:\Program Files (x86)\Steam\steamapps\common\Nioh`.
5. Abra o jogo pela Steam. Nas configurações do jogo, deixe o modo de **60 fps**. O mod cuida do resto.

**Para desinstalar**, apague esses arquivos e pastas da pasta do jogo, e também `ReShade.ini`, `ReShade.log`, `ReShadePreset_Luma.ini` e `Luma-Nioh.addon.off`, se existirem. Se você tinha o seu ReShade, devolva o seu `dxgi.dll` e o seu `ReShade.ini`.

### Requisitos

- A versão atual de Nioh: Complete Edition na Steam. Outras versões do executável não são suportadas.
- Windows 10 ou 11, 64 bits.
- Para passar de 60 fps: um monitor acima de 60 Hz.
- RAM e memória de vídeo livres. O mod deixa buffers e texturas prontos, usando até 1/6 da memória de vídeo (1/3 em placas com 24 GB ou mais).

Você precisa de um limitador de fps. O recomendado é o RivaTuner Statistics Server (veja abaixo).

### Limite de fps (RivaTuner)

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

### Ultrawide

Não precisa configurar nada: o mod lê a resolução atual do monitor quando o jogo abre. No launcher do jogo, qualquer resolução serve, porque todas viram a do monitor. A opção de qualidade de renderização continua valendo.

- O jogo mostra mais dos lados e mantém o enquadramento vertical.
- A HUD (vida, itens, bússola e armas) vai para as bordas da tela. Os menus ficam no centro. `HudCorners=0` mantém a HUD na área 16:9.
- As cutscenes renderizadas pelo jogo ocupam a tela toda. Os vídeos gravados são 16:9, então ficam centralizados, com faixas pretas dos lados.
- O mod Nioh Any Aspect Ratio (`Nioh_ARFix.asi`) não é carregado enquanto isto está ativo, porque os dois mudam as mesmas coisas.

### Luma: HDR e extras visuais

O pacote inclui o [Luma Framework](https://github.com/Filoppi/Luma-Framework), de **Pumbo (Filippo Tarpini)**, sem nenhuma mudança nos arquivos dele. Ele muda o visual do jogo de propósito:

- HDR, quando o HDR do Windows está ligado, com cores e tons refeitos, também nos vídeos.
- Bloom mais fraco, e sem esticar um dos tipos de bloom em ultrawide.
- FXAA (o jogo não tem antisserrilhado) e uma opção para tirar a vinheta.

Sem HDR, o Luma foi feito para manter a imagem em SDR e aplicar as outras mudanças. Isso ainda não foi testado em um monitor sem HDR; se algo ficar estranho, desligue o Luma.

**Para desligar**, use `[Luma] Enable=0` no `NiohStutterFix.ini` e reabra o jogo: o visual volta a ser o original. Para ajustar cada item, aperte **Home** no jogo e abra a aba do Luma.

Com o Luma ligado, os efeitos do ReShade que você já usava ficam de lado (`ReShadePreset_Luma.ini`), porque foram feitos para a imagem sem HDR. Eles voltam quando o Luma é desligado.

O Luma tem licença própria, só para uso não comercial (veja `Licenses/Luma_LICENSE.md`).

### Configurações principais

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

### Teclas

Cada tecla grava a escolha no arquivo ini.

| Tecla | Função |
|---|---|
| F7 | Motion blur: 1 bip = original, 2 = metade, 3 = desligado |
| F10 | Roupa: 2 bips = em todo frame (recomendado) |

Desde a v1.5.2, F5, F8, F9 e F11 não fazem nada no jogo normal. Elas mudavam a velocidade do jogo se apertadas sem querer.

### Outros mods

- **ReShade** funciona normalmente. O pacote traz o ReShade 6.9.1 que acompanha o Luma. Os seus efeitos ficam desligados enquanto o Luma está ligado.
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

MIT (see [LICENSE](LICENSE)). The files in `src/nioh1fix/` keep their own MIT license, Luma (by Pumbo) and ReShade (by crosire), included in the releases, keep theirs, and the ultrawide support uses game locations from an MIT-licensed mod (see [THIRD_PARTY_LICENSES.txt](THIRD_PARTY_LICENSES.txt)).

This is an unofficial fan project with no ties to Koei Tecmo or Team Ninja. No game files are included.
