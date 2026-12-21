# Importer

The importer turns an X-Wing Alliance Upgrade installation into an OpenXWA
mod. It works with XWAU and with the TIE Fighter Total Conversion (TFTC).
It is in the **Mods** tab of OpenXWA's options. It only reads the
installation, and never changes it.

This page is for modders who work on an imported mod: which files an import
writes, and how to keep your changes when you import again.

## What an import writes

An import is a complete mod, with `mod.yaml` and the folders that
[The mod folder](mod_folder.md) describes:

| Part | Files |
|-|-|
| Models | `flight/models/<key>.glb`, for each model that the installation uses, and the settings of each model in `flight/models/<key>.yaml` |
| Effects | the effect libraries of the models' animated materials, and `surface_effects.yaml`, in `flight/effects/` |
| Explosions | flat flipbooks of the explosions and the other animated images, in `flight/effects/flipbooks/`, and `flight/effects/effects.yaml`, which plays them ([Explosions](#explosions)) |
| Craft | `flight/object_types/`, `flight/craft_types/`, `flight/hud.yaml` and `flight/sounds.yaml` |
| Missions | the mission files in `flight/missions/`, the `.TIE` files, mission lists, sounds and music in `game/`, the list of removed original sounds in `game/files.yaml`, and `flight/flight.yaml` |
| Skies | the cube images and `flight/environments/environments.yaml` |
| Hangars | `flight/hangars.yaml` |
| Menus | the menu art, room animations, movies, fonts and awards in `frontend/` |
| Flight art | the image groups in `resdata/`, and the flight fonts |
| Text | `text/strings.yaml` |

The import gives the mod its own pilots when the installation's
`Missions/MISSION.LST` has other mission numbers or mission files than the
original game's. It then writes the `campaign` key in `mod.yaml`
([The mod folder](mod_folder.md#pilots)). The campaign name is made from the
first line of the installation's `Modname.txt`: `TFTC Reimagined` gives
`tftc-reimagined`.

The import also writes its log, `import.log`, in the mod folder. The log
ends with a list of the installation's features that the import doesn't
convert, and how many times it found each one. The mod works without them.
[XWAU and TFTC support](xwau_support.md) lists the features that OpenXWA
supports.

## Explosions

The importer turns the animated image groups that OpenXWA's effects play,
such as the explosions, the sparks, the chaff and the debris, into flat
flipbooks ([Effects](effects.md#making-a-flat-flipbook)). A flipbook blends
from one picture to the next, so the explosions play smoothly. The
explosion groups 2000 to 2006 also get a flipbook for each of XWAU's
alternative sets, and each explosion picks one of them at random. The
flipbooks are named after their group: `group_2000`, and for the sets
`group_2000_alt1` to `group_2000_alt4` and `group_2000_ds2`.

`flight/effects/effects.yaml` holds the stock effects and emitters that
play these groups, changed to play the flipbooks. They keep their names, so
they replace the stock ones ([Stock effects](effects.md#stock-effects)). Each explosion lasts as
long as its flipbook (`lifetime_ms: flipbook`).

The groups that only the effects show, such as 2000 to 2006, have no atlas
in `resdata/`. An effect of yours that names such a group, such as
`flipbook: 2000`, shows the original game's images: name its flipbook
instead, such as `flipbook: group_2000`. The classic renderer shows the
original game's images too.

## Editing an imported mod

A new import of a mod replaces the whole mod folder. Changes that you made
in the mod folder, such as in its YAML files, are lost. Keep a copy of the
files that you changed, and copy your changes back after the import. In
`flight/effects/effects.yaml`, copy back your own effects, not the whole
file: the new file's effects play the new flipbooks, and without them, the
explosions show the original game's images.

To edit the models and the effects, turn on **Keep Authoring Files**. The
import then also saves their sources, so that you can edit them in
Blender. It saves them in the **Authoring Folder**,
`<mod folder>-authoring` by default. That folder needs about as much disk
space as the mod, and a new import keeps your work in it.

The authoring folder is a project of the Blender add-on, with the layout
that [Tools](tools.md#projects) describes:

```text
my-mod-authoring/
  models/<key>/<key>.gltf    the models, with their textures
  effects/<library>/         the effect libraries
  effects/surface_effects.yaml
  import.json                what the importer wrote
```

The importer cooks the mod's models and effects from this folder. You can
also build the mod from it yourself, with `aeron_gltf_cook --build-project`.
See [Tools](tools.md#aeron_gltf_cook).

`import.json` lists each model and effect library that the importer wrote,
with the size and time of each of its files. When you import again:

| The entry is | The importer |
|-|-|
| as the importer wrote it | replaces it with the new version |
| changed since the importer wrote it | keeps it, and cooks your version |
| missing | imports it |
| one that the importer didn't write, such as a model of your own | keeps it, and cooks it into the mod |

So your edited models and new models stay in the mod after an update. To
get the new version of a model that you changed, delete its folder in the
authoring folder before you import.

A new import reuses the old mod's models when the installation has the same
version and the same OPT files. It doesn't detect other changes to the
installation, such as an edited `.ini` file. After such a change, delete
the mod and import it again.
