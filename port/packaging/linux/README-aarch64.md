# reG2, portable Linux build (aarch64)

Start the game with `./reg2`. GTA2's files are not included: on the first start, choose your GTA2
folder, its installer or a disc image, and the game's data is copied to `~/.local/share/reG2/`
(`$XDG_DATA_HOME/reG2/`), with the settings and saves. `./reg2 --setup` shows the setup again.
`README-port.md` describes the port.

The game brings SDL 3 and OpenAL Soft (`bin/`) and takes the rest from the system: glibc 2.29 or
later, OpenGL (Mesa, or NVIDIA's driver), X11 or Wayland, and PulseAudio (which PipeWire also serves)
or ALSA. Desktop distributions have them installed; `./reg2` says which are missing. Built like the
x86_64 package, for 64-bit ARM: Raspberry Pi OS (64-bit) on a Raspberry Pi 4 or 5, Arch Linux ARM, Debian and Ubuntu arm64, Asahi Linux. Without a GPU driver,
Mesa's software OpenGL (llvmpipe) draws the game on the CPU: lower the resolution and keep the CLASSIC graphics. A Raspberry Pi 5 draws the game at 60 fps in 1080p with the CLASSIC graphics, and at about 12 with ENHANCED: on a Raspberry Pi, set GRAPHICS > PRESET to CLASSIC.

On a minimal system, the libraries to install:

```bash
# Debian and Ubuntu
sudo apt install libgl1 libegl1 libgl1-mesa-dri libx11-6 libxext6 libxi6 libxcursor1 libxrandr2 libxss1 \
    libxkbcommon0 libwayland-client0 libwayland-cursor0 libwayland-egl1 libdecor-0-0 libpulse0
# Arch Linux and Arch Linux ARM
sudo pacman -S mesa libglvnd libx11 libxext libxi libxcursor libxrandr libxss libxkbcommon wayland \
    libdecor libpulse
```

The setup's file chooser is the desktop's (xdg-desktop-portal), or zenity.

## Contents

- `reg2`: checks the libraries, then starts `bin/reg2`.
- `bin/reg2`: the game, SDL 3 built in, which finds `libopenal.so.1` (3D sound) next to itself.
- `reG2.png`: the icon, for a desktop launcher.
- `licenses/`: the licences of reG2 (AGPL 3.0 or later, with its NOTICE), SDL 3, OpenAL Soft (LGPL), libbink (LGPL, the movies), and libarchive, unshield, zlib and xz, which
  the game links for its setup.
