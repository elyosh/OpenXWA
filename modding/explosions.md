# Explosions

The game draws its explosions as animated sprites: the image groups 2000
to 2006 for explosions, and 3000 for the sparks of laser hits on hulls. A
mod can replace them with explosion volumes: 3D explosions made from a
smoke and fire simulation. You choose which groups become volumes. The
other groups keep the mod's sprites.

## Files

The files go in `flight/explosions/`:

| File | What it is |
|-|-|
| `<name>.volume`, `<name>.yaml` | an explosion volume |
| `<name>_flipbook.yaml`, `<name>_flipbook.ktx2` | the volume's flipbook: pictures of the volume, used as its sprites |
| `explosions.yaml` | the groups drawn as volumes, with the volume and the scale of each |

A volume is made from an EmberGen simulation with the `volume_fit` and
`volume_bake pack` tools. This page doesn't cover that step yet.

## explosions.yaml

```yaml
groups:
  2000: {volume: explosion001, scale: 3.5}
  2001: {volume: explosion001, scale: 3.5}
  2006: {volume: big_blast, scale: 3.5}
  3000: {volume: explosion001, scale: 0.45}
```

Each key is an image group: 2000 to 2006, or 3000. Each group has these
keys:

| Key | Meaning |
|-|-|
| `volume` | The name of the volume, without its extension. Letters, digits, `_` and `-`. |
| `scale` | How large the explosion is (see [Size](#size)). Above 0, and at most 1000. |

Several groups can use the same volume. They share its flipbook, so the
game loads it once.

A group that isn't in the file keeps the mod's sprites. To keep sprites
for every explosion, leave the file out.

If `explosions.yaml` has a mistake, or a volume in it has no flipbook, the
game stops with an error that names the file.

## Size

When the game creates an explosion, it gives it a size, called its extent.
The extent depends on what the explosion is:

| Explosion | Extent |
|-|-|
| A fighter or a piece of debris blows up | the length of its model |
| A transport, freighter, starship or station blows up | an eighth of the length of its model |
| A capital ship breaks up (group 2006) | the length of its model, shared between the 1 to 4 explosions along it |
| A component of a craft is destroyed | the length of the component |
| A damaged hull explodes in places | a sixteenth of the length of the craft |
| A warhead hits a craft | a fixed size |
| A laser hits a hull without shields (group 3000) | a fixed size, about two thirds of a warhead's |

The length of a model is the longest side of its bounding box.

The largest box that the volume's smoke fills during the explosion is
`scale` times the extent. So a fighter's explosion with a scale of 3.5 is
3.5 times as long as the fighter. The flipbook's sprites are drawn at the
same size as the volume.

A scale of 3.5 for the explosions and 0.45 for the sparks gives about the
same sizes as the sprites of X-Wing Alliance Upgrade.

The player can also make all the volumes larger or smaller with the
`effects.volume_explosion_size` setting. This doesn't change the sprites.

The `explosions` section of `flight/flight.yaml` can make the explosions
of destroyed craft stop moving. See [Flight](flight.md#explosions).

## How long an explosion lasts

An explosion lasts as long as its volume: the flipbook has one picture for
each 64 ms step of the game, from the start of the volume to its end. The
game ends the explosion after its last picture.

The game uses this time in its simulation. A film or a multiplayer game
plays correctly only with the same mod.

## The flipbook

The game shows the flipbook instead of the volume:

- when the player turns volume explosions off (`effects.volume_explosions`
  in the settings, or Effects > Explosions in the debug menu);
- on the map and in the targeting computer.

The flipbook shows the volume from one side, lit by a sun from the upper
left. Each sprite is as bright as its volume. When the player makes the
volumes brighter or darker with `effects.volume_explosion_authored_ev100`,
the sprites follow.

## Making the flipbook

`volume_bake flipbook` makes a volume's flipbook and adds groups to
`explosions.yaml`:

```sh
volume_bake flipbook <mod>/flight/explosions explosion001 2000:3.5 2001:3.5 3000:0.45
```

The first two arguments are the folder and the name of the volume. Each
group after them is `<group>:<scale>`. The command keeps the groups that
are already in `explosions.yaml`. Run it again for each volume. When you
change only a scale, you can edit `explosions.yaml` instead.

The command draws the volume with `scene_capture`, which must be next to
`volume_bake`. It takes about 10 seconds.

| Option | Meaning |
|-|-|
| `--pixels N` | The width of each picture, in pixels. 512 by default. |
| `--sun X,Y,Z` | The direction of the sun: x to the right, y up, z away from the viewer. By default, from the upper left, in front. |
| `--ambient A` | The brightness of the light from all around. 0 by default. |
| `--scene-capture PATH` | Where `scene_capture` is. |
| `--work DIR` | Keeps the pictures of the volume in a new folder `DIR`. By default, they're deleted. |

## Testing

Turn volume explosions on in the settings (`effects.volume_explosions:
true`), or in the debug menu under Effects > Explosions. The Explosions
window lists the volumes that the game loaded, and how many explosions it
draws as volumes and as sprites.

If the mod has volumes in `flight/explosions/` but no `explosions.yaml`,
the game can still draw them, for tests: every explosion of the groups 2000
to 2006 then picks one of the volumes, at the size of the mod's sprites.
Ship an `explosions.yaml` with your mod.
