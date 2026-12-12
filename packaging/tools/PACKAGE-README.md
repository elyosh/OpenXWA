# OpenXWA modding tools

These tools make the files of OpenXWA mods. Use the tools from the same
release as the game, because the files they write must match it.

| Tool | What it does | Guide |
|-|-|-|
| `effect_bake` | Bakes the flipbooks of the effects, from EmberGen exports or PNG pictures | [Effects](https://github.com/elyosh/OpenXWA/blob/main/modding/effects.md) |
| `environment_bake` | Bakes the images of a sky | [Environments](https://github.com/elyosh/OpenXWA/blob/main/modding/environments.md) |
| `xwa_image_cook` | Builds an atlas of 2D images from PNG files | [Images](https://github.com/elyosh/OpenXWA/blob/main/modding/images.md) |
| `aeron_gltf_cook` | Cooks glTF models into `.glb` files, and builds effect libraries | [Tools](https://github.com/elyosh/OpenXWA/blob/main/modding/tools.md) |
| `opt2gltf` | Converts an OPT model of the original game into a glTF model | [Tools](https://github.com/elyosh/OpenXWA/blob/main/modding/tools.md) |
| `xwa_mod_import` | Imports an X-Wing Alliance Upgrade installation as an OpenXWA mod, like the Mods tab of the game's options | [Tools](https://github.com/elyosh/OpenXWA/blob/main/modding/tools.md) |

Run them from a terminal. Each one prints its options when you run it
without any.

`aeron_gltf_cook` and `xwa_mod_import` use a neural network to remove the
noise from the light that they bake, and `xwa_mod_import` uses another one
to restore textures. The networks' weights are in the `networks` folder.
`xwa_mod_import` also reads the `resources` folder. Keep both folders next
to the tools.

## The Blender add-on

The `blender` folder holds the Blender add-on, which imports, edits and
exports models. It needs Blender 5.0 or later. To install it, open Edit >
Preferences > Get Extensions in Blender, choose Install from Disk, and pick
the zip file. Don't unzip it.

The add-on has its own copies of `aeron_gltf_cook` and `opt2gltf`. Its
**Bake Probes** button needs `environment_bake`: set the add-on's
`environment_bake` preference to the one in this folder.

## Linux

`effect_bake volume-flipbook` needs a graphics card with Vulkan, and so
does `xwa_mod_import` when it bakes light or restores textures. The other
tools and commands don't need one.

`xwa_mod_import` also needs libcurl (`libcurl.so.4`), which most systems
have.

## macOS

Release packages are signed and checked by Apple. The first time each tool
runs, macOS checks it online, so it needs an internet connection then.

Development builds aren't signed, so macOS blocks each tool the first time
it runs. To allow it, click **Open Anyway** in **System Settings** >
**Privacy & Security**, then run the tool again.

## Licences

The `licenses` folder holds the licences of the code that the tools
include.
