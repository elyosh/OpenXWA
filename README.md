# OpenXWA

[![GitHub Release](https://img.shields.io/github/v/release/elyosh/OpenXWA)](https://github.com/elyosh/OpenXWA/releases/latest)
[![Visit our Discord server](https://img.shields.io/discord/1533001488391995442)](https://discord.gg/WBvYzczWfG)

![Screenshot of the Azzameen hangar in OpenXWA](assets/openxwa_hangar.jpg)

OpenXWA is an open-source reimplementation of the 1999 game *Star Wars:
X-Wing Alliance* for Windows, macOS, and Linux. It runs the original game data
natively on current systems while preserving the original experience and
offering optional modern enhancements.

> [!IMPORTANT]
> OpenXWA does not include any content from the original game. A complete
> installation of *X-Wing Alliance* is required.
>
> The game is available from
> [GOG](https://www.gog.com/en/game/star_wars_xwing_alliance) and
> [Steam](https://store.steampowered.com/app/361670/STAR_WARS__XWing_Alliance/).

## Graphics

OpenXWA offers classic and modern graphics modes. Classic mode preserves the
original game's appearance, while modern mode adds high-resolution rendering,
advanced lighting, and more spectacular hyperspace jumps.

Modern graphics include:

- native widescreen rendering at the display resolution
- cascaded directional shadows, ambient occlusion, bloom, and motion blur
- anisotropic texture filtering
- 2x, 4x, or 8x MSAA
- AMD FidelityFX FSR 3.1.4 temporal anti-aliasing and upscaling
- HDR output
- surround view across three screens

## Mods

OpenXWA can play the [*X-Wing Alliance Upgrade*](https://www.xwaupgrade.com/)
(XWAU) and the
[*TIE Fighter Total Conversion*](https://sites.google.com/view/tie-fighter-total-conversion)
(TFTC), two great fan projects.

First download XWAU or TFTC from its website and install it with its own
steps. Then point the importer in the **Mods** tab of **OpenXWA Options** at
that installation. It converts it into an OpenXWA mod. The import only reads
the installation and never changes it.
[XWAU and TFTC support](modding/xwau_support.md) lists which of their
features work.

To make your own mod, see [Making mods for OpenXWA](modding/README.md). Each
release also has a tools package with the modding tools and a Blender add-on.

Many of OpenXWA's modding features and algorithms come from these projects.
Thanks to their teams for their work.

## Smoother flight and modern controls

Single-player flight can run at a higher simulation rate for smoother motion
and more responsive input on modern displays. A classic timing mode remains
available when the original timing is preferred.

OpenXWA adds mouse flight control in both Virtual Stick and Direct modes, with
adjustable sensitivity and Y-axis inversion. Flight can be played with a mouse
and keyboard, so a joystick or gamepad is no longer required. Modern gamepads
and joysticks are also supported, with force-feedback effects translated to
gamepad rumble. Several controllers can be used at once, such as a HOTAS
stick, throttle and pedals. Keyboard keys and controller buttons can be
rebound.

## VR and head tracking

OpenXWA supports OpenXR VR headsets on Windows and Linux. The flight is shown
in 3D in the headset, and the menus on a virtual screen. With VR controllers,
you can fly and press the cockpit's buttons with your hands.

On a regular screen, head tracking turns and moves the cockpit view. It
works with TrackIR on Windows, and with OpenTrack on every platform.

## 3D audio

Flight sounds are placed in 3D. With headphones, a dedicated mode lets you
hear where each sound comes from. 5.1 and 7.1 speakers are also supported.

## Multiplayer

Up to eight players can fly skirmishes and melees together over the internet,
from the **Multiplayer** screen of the combat simulator. All players need the
same version of OpenXWA and the same mod.

If you report a multiplayer problem, please include the `diagnostics` folder
of every player in the game:

| Platform | Folder |
|---|---|
| Windows | `%APPDATA%\TotallyOpen\OpenXWA\diagnostics` |
| macOS | `~/Library/Application Support/TotallyOpen/OpenXWA/diagnostics` |
| Linux | `~/.local/share/TotallyOpen/OpenXWA/diagnostics` |

## Getting started

1. Download the latest package for your platform from
   [GitHub Releases](https://github.com/elyosh/OpenXWA/releases/latest).
2. Extract or install the package and launch OpenXWA.
3. At the first start, choose the folder where *X-Wing Alliance* is installed.
4. To fly with a mouse, open **OpenXWA Options** in the options datapad and
   enable **Mouse Flight Control** in the **Mouse** tab.

To try features before they are released, download the
[development build](https://github.com/elyosh/OpenXWA/releases/tag/development)
instead. It's updated after every change and may have new bugs. It updates
itself to newer development builds.

Useful shortcuts:

| Key | Action |
|---|---|
| `Ctrl`+`F5` | Switch between modern and classic graphics |
| `Ctrl`+`Alt`+`M` | Release or recapture the mouse during flight |

## Supported platforms

| Platform | Target | Graphics backend |
|---|---|---|
| Windows | x86-64 | Direct3D 12 or Vulkan |
| macOS | macOS 13 or later; arm64 or x86-64 | Metal |
| Linux | x86-64; glibc 2.35 or later | Vulkan |

OpenXWA needs a modern GPU.

## Current state

The original functions have been reimplemented, including multiplayer and the
digital iMUSE audio engine.

OpenXWA remains under active development. Bugs and differences from the
original game are still possible despite this level of coverage. Multiplayer
is new and needs more testing.

## OpenXW, OpenTIE, and OpenXvT

Fans of Totally Games' space simulators may also be interested in
[OpenXW](https://github.com/elyosh/OpenXW), an open-source reimplementation
of *Star Wars: X-Wing*,
[OpenTIE](https://github.com/elyosh/OpenTIE), an open-source reimplementation
of *Star Wars: TIE Fighter*, and
[OpenXvT](https://github.com/elyosh/OpenXvT), an open-source reimplementation
of *Star Wars: X-Wing vs. TIE Fighter* with *Balance of Power*. All run on
Windows, macOS, and Linux.

## Community

Join the [TotallyOpen Discord server](https://discord.gg/WBvYzczWfG) to discuss
OpenXWA, OpenXW, OpenTIE, OpenXvT, development, and the Totally Games flight
simulators.

## Building from source

See the build guides for [Windows](packaging/windows/README.md),
[macOS](packaging/macos/README.md), and [Linux](packaging/linux/README.md).
For a local build, first build the pinned dependencies as
[aeron/packaging/dependencies/README.md](aeron/packaging/dependencies/README.md)
describes.

## Code signing policy

Free code signing provided by [SignPath.io](https://about.signpath.io),
certificate by [SignPath Foundation](https://signpath.org).

- Committers and reviewers: [Adrien Moulin](https://github.com/elyosh)
- Approvers: [Adrien Moulin](https://github.com/elyosh)

## Privacy policy

This program will not transfer any information to other networked systems
unless specifically requested by the user or the person installing or
operating it.
