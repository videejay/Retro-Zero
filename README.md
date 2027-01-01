# Retro-Zero

![Retro Zero running on Cardputer Zero](retro_zero_01.jpg)

Retro-Zero is a  Libretro-based emulator frontend designed for the **Cardputer Zero**.


## Supported systems

| Name | Core | Supported extensions |
|---|---|---|
| Nintendo Entertainment System | QuickNES | `.nes`, `.fds`, `.unf`, `.unif` |
| Super Nintendo | Snes9x | `.sfc`, `.smc`, `.fig`, `.swc`, `.bs`, `.st` |
| Game Boy | Gearboy | `.gb` |
| Game Boy Color | Gearboy | `.gbc`, `.gb` |
| Game Boy Advance | mGBA | `.gba`, `.gbc`, `.gb`, `.zip` |
| Nintendo 64 | Mupen64Plus GLES2 | `.n64`, `.v64`, `.z64`, `.bin` |
| Mega Drive / Genesis | Genesis Plus GX | `.md`, `.gen`, `.bin`, `.smd` |
| Master System | Genesis Plus GX | `.sms` |
| Game Gear | Genesis Plus GX | `.gg` |
| Dreamcast | Flycast | `.cdi`, `.gdi`, `.chd` |
| Naomi / Atomiswave | Flycast | `.zip` |
| Neo Geo | FBNeo | `.zip` |
| Neo Geo Pocket | Mednafen NGP | `.ngp`, `.ngc` |
| FBNeo Arcade | FBNeo | `.zip` |
| MAME 2010 | MAME 2010 | `.zip` |
| PlayStation | PCSX ReARMed | `.cue`, `.bin`, `.chd`, `.pbp`, `.iso`, `.m3u` |
| PSP | PPSSPP | `.iso`, `.cso`, `.pbp`, `.elf`, `.prx`, `.chd` |
| PC Engine | Mednafen PCE Fast | `.pce`, `.sgx` |
| MSX / MSX2 | blueMSX | `.rom`, `.mx1`, `.mx2` |
| Atari 2600 | Stella 2014 | `.a26`, `.bin` |
| Atari 7800 | ProSystem | `.a78`, `.bin` |
| Atari Lynx | Handy | `.lnx` |
| WonderSwan | Mednafen WonderSwan | `.ws`, `.wsc` |


## Emulator cores

The emulator cores used by this project are prebuilt Libretro `.so` cores for the **Cardputer Zero / ARM64 Linux** environment.

Cores are **not all required to be present upfront**. Each core is downloaded on demand the first time it is needed, if the corresponding `.so` file is not already available locally.

If needed, cores can also be added manually by placing the `.so` files in:

```txt
~/retrozero/cores
```

For example:

```txt
~/retrozero/cores/quicknes_libretro.so
~/retrozero/cores/snes9x_libretro.so
~/retrozero/cores/mupen64plus_libretro.so
~/retrozero/cores/ppsspp_libretro.so
```

## ROM directories

By default, ROMs are expected under:

| System | Directory |
|---|---|
| NES | `~/roms/nes` |
| SNES | `~/roms/snes` |
| GB | `~/roms/gb` |
| GBC | `~/roms/gbc` |
| GBA | `~/roms/gba` |
| N64 | `~/roms/n64` |
| Mega Drive | `~/roms/md` |
| Master System | `~/roms/sms` |
| Game Gear | `~/roms/gg` |
| Dreamcast | `~/roms/dc` |
| Naomi / Atomiswave | `~/roms/naomi` |
| Neo Geo | `~/roms/neogeo` |
| FBNeo | `~/roms/fbn` |
| MAME | `~/roms/mame` |
| PS1 | `~/roms/ps1` |
| PSP | `~/roms/psp` |
| PC Engine | `~/roms/pce` |
| MSX | `~/roms/msx` |
| Atari 2600 | `~/roms/a2600` |
| Atari 7800 | `~/roms/a7800` |
| Atari Lynx | `~/roms/lynx` |
| WonderSwan | `~/roms/ws` |

You can use the **ROM Upload** features to directly import ROM to your device.

## Controls
You can rebind the keys to external USB or Bluetooth controllers, making the controls more flexible.

[Cardputer-Accessories repo](https://github.com/AndreiVladescu/Cardputer-Accessories) to get the 3D model for D-Pad that you can put on the Cardputer's keys. 

[![A render of the 3D DPAD model](https://github.com/geo-tp/Cardputer-Game-Station-Emulators/raw/xip_load/images/cardputer_gamepad_render.jpg
)](https://github.com/AndreiVladescu/Cardputer-Accessories)


## HDMI output

Enable **Settings > Video: HDMI output** to use a connected HDMI display. Games run there instead of on the built-in screen.

- The launcher, including the game list, is shown on HDMI and on the built-in screen.
- A display plugged in while the launcher is open is picked up within a few seconds. Plugged in during a game, it is used from the next start.
- Sound follows the game to HDMI. Set `PULSE_SINK` to choose another output.
- With the Raspberry Pi desktop running on HDMI, the game opens as a fullscreen window above it.
- Without a desktop, the game is scaled in software to the current HDMI mode. If it runs slowly, use a lower mode such as 1280x720. VSync is off there by default, set `CP0_FBDEV_VSYNC=1` to enable it.
- When starting a core from the command line, set `CP0_HDMI_OUTPUT=1`.

### Gamepads

USB and Bluetooth gamepads work without setup. The first two to press a button play as players 1 and 2.

- Menus: D-pad or stick to move, L/R to page through ROMs, A or Start to confirm, B to go back.
- In a game: hold Select+Start or Home for 1 second to return to the game list. Home+Start returns at once.
- Buttons bound in **Settings > Input: Remap buttons** replace the default function and control player 1.
- If a Bluetooth gamepad reacts late, turn on **Settings > Wi-Fi: Off while playing**. Wi-Fi and Bluetooth share one radio. Wi-Fi comes back when you return to the launcher, reconnecting can take a minute or two. This needs NetworkManager.
- Connect the gamepad before starting a game. It is not detected again until the next start.

## Saves

Save files are stored under:

```txt
~/retrozero/saves/
```

Each system has its own save subdirectory.

Example:

```txt
~/retrozero/saves/n64
~/retrozero/saves/ps1
~/retrozero/saves/psp
~/retrozero/saves/gba
```

---
