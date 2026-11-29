# Explosions

A mod can change how the HD renderer draws explosions in two ways:

- **Effect files** (`flight/effects/explosion_effects.yaml`): named effects,
  made of layers such as six-way flipbooks, volumes, flat sprites, flashes
  and shockwaves, and rules that pick an effect for each explosion from
  what caused it: a destroyed craft, a warhead hit, a hull explosion of a
  dying ship, and so on. See [Effects](#effects) and [Rules](#rules).
- **`flight/explosions/explosions.yaml`**: a six-way flipbook or an
  explosion volume for each of the image groups 2000 to 2006 and 3000.
  Explosions that no rule gives an effect are still drawn this way. The
  file also still sets how long the explosions of its six-way groups last.
  See [explosions.yaml](#explosionsyaml).

An explosion that gets nothing from either file is drawn with the mod's
sprites, or the game's. The classic renderer always draws the original
sprites.

## Files

| File | What it is |
|-|-|
| `flight/effects/explosion_effects.yaml` | the effects and the rules |
| `flight/effects/flipbooks/<name>_sixway.yaml` and its textures | the six-way flipbooks that the effects use |
| `flight/effects/volumes/<name>.volume`, `<name>.yaml` | the explosion volumes that the effects use |
| `flight/effects/volumes/<name>_flipbook.yaml`, `<name>_flipbook.ktx2` | a volume's flat flipbook, drawn when the volume isn't |
| `flight/explosions/explosions.yaml` | the groups drawn as six-way flipbooks or volumes |
| `flight/explosions/<name>_sixway.yaml`, `<name>.volume`, ... | the flipbooks and volumes of `explosions.yaml` |

`flight/effects/` also holds the libraries of animated materials
([Materials](materials.md)), so a library can't be named
`explosion_effects`, `particle_effects`, `trail_effects`, `flipbooks` or
`volumes`.

`volume_bake sixway` makes a six-way flipbook and `volume_bake pack` a
volume, from an EmberGen simulation. This page doesn't cover these steps
yet.

OpenXWA has stock effects in the same format, in
`resources/remaster/effects/explosion_effects.yaml`. An effect in the mod
replaces the stock effect with the same name, and a mod rule for a cause
replaces the stock rule for that cause. There are no stock effects yet.

## Effects

```yaml
effects:
  fighter_blast:
    light: {from: sixway, strength: 1.0}
    layers:
      - sixway: explosion001
        size: {of: source, scale: [3.0, 4.0]}   # 3 to 4 times the fighter's length
        speed: [0.45, 0.55]
        mirror: random
      - flash: {image_group: 1000, frame: 3, color: [4, 3, 2], duration_ms: 150, fade_out_ms: 100}
        size: {of: source, scale: 3}

  capital_blast:
    layers:
      - sixway: explosion001
        size: {of: source, scale: 0.5, max_m: 900}
      - sixway: explosion001                    # extra fireballs, thrown out
        count: [3, 5]
        size: {of: source, scale: [0.08, 0.15], min_m: 40}
        spread: {shape: shell, of: source, scale: 0.2, even: true, jitter_degrees: 20}
        delay_ms: [0, 900]
        motion: {inherit: 1, speed_m_per_s: [20, 40], drag_per_s: 0.5}
      - shockwave: {image_group: 1000, frame: 3, plane: random, duration_ms: 1500}
        size: {start: {metres: 0}, end: {of: source, scale: 2}}

  hull_burst:
    variants:                                   # one is picked for each explosion
      - {weight: 2, layers: [{sixway: small_blast_a, size: {of: source, scale: 0.2}}]}
      - {weight: 1, layers: [{sixway: small_blast_b, size: {of: source, scale: 0.2}}]}
```

An effect has either `layers` or `variants`, a list of `{weight, layers}`.
Each explosion picks one variant, and variants with more weight are picked
more often. An effect can also have a `light` ([The light](#the-light)),
and a `lifetime_ms` that the game doesn't use yet.

Effect names are lower-case letters, digits and `_`.

### Layer kinds

Each layer has one of these keys, which says what it draws:

| Kind | What it draws | What its `size` is |
|-|-|-|
| `sixway: NAME` | the six-way flipbook `flipbooks/NAME_sixway.yaml`, lit by the scene | the largest box of its smoke over its life |
| `volume: NAME` | the volume `volumes/NAME.volume`, lit by the scene, with a fallback for when it isn't drawn ([Volume layers](#volume-layers)) | the largest box of its smoke over its life |
| `sprite: GROUP` | the images of an image group, unlit, glowing | the width of the group's widest image. The other images keep their width relative to it |
| `flash` | a lens flare at the explosion, and an image if it has `image_group` | its image's width |
| `shockwave` | a flat ring fixed in the world, in a plane, growing from `size.start` to `size.end` | its width |

A flash or a shockwave can have its other keys in its own map, as in the
example, or next to it in the layer.

### Layer keys

A key marked "random" can be a range, `[low, high]`. Each explosion then
picks its own value, and keeps it for its whole life
([Randomness](#randomness)).

| Key | Kinds | Meaning | Default | Random |
|-|-|-|-|-|
| `size` | all | a length ([Lengths](#lengths)); for a shockwave, `{start, end}`, two lengths | needed, except for a flash without an image | yes |
| `count` | all | how many copies of the layer | 1 | yes |
| `offset` | all | moves the layer along an axis: `{along: AXIS, metres: M}`, or a length `of: source` ([Where a layer is](#where-a-layer-is)) | none | yes |
| `offset_m` | all | moves the layer by `[x, y, z]` metres in the effect's axes: +X right, +Y up, +Z forward | none | no |
| `spread` | all | puts each copy at its own point ([Where a layer is](#where-a-layer-is)) | none | yes |
| `motion` | all | how the layer moves ([How a layer moves](#how-a-layer-moves)) | `object` | yes |
| `delay_ms` | all | when the layer starts, after the explosion | 0 | yes |
| `speed` | `sixway`, `sprite`, `volume` | how fast it plays: a number, or `{reference_m, follows_size, times}` ([Randomness](#randomness)). Volumes only play well up to 1 | 1 | yes |
| `start_ms` | `sixway`, `volume` | how far into its flipbook or volume it starts | 0 | yes |
| `frames_per_s` | `sprite` | how fast its images play. Without it, its images play once over `duration_ms` | none | yes |
| `loop` | `sixway`, `sprite` | starts again when it ends. Six-way flipbooks aren't baked to loop yet, so they jump when they start again | `false` | no |
| `duration_ms` | `sprite`, `flash`, `shockwave` | how long it shows. A sprite needs it or `frames_per_s` | needed for a flash and a shockwave | yes |
| `fade_in_ms`, `fade_out_ms` | all | how long the opacity takes to rise from 0 at the start, and to fall to 0 at the end | 0 | yes |
| `opacity` | all | multiplies the opacity | 1 | yes |
| `roll` | `sixway`, `sprite`, `flash` | the starting roll on screen, in degrees, or `random` | `random` | yes |
| `roll_rate_degrees` | `sixway`, `sprite`, `flash` | turns it on screen, in degrees per second | 0 | yes |
| `mirror` | `sixway`, `sprite` | `true`, `false` or `random`: flips the picture left to right. A six-way flipbook's lighting is flipped too | `false` | |
| `rotation` | `volume` | `random`, or `{along: AXIS}` to point the volume's up along one of the effect's axes | `random` | |
| `fallback` | `volume` | a layer drawn when the volume isn't | the volume's flat flipbook | no |
| `smoke_tint` | `sixway` | `[r, g, b]`, multiplies the smoke's colour, for black soot or green smoke | `[1, 1, 1]` | each channel |
| `fire_tint` | `sixway` | `[r, g, b]`, multiplies the fire's colour, for a redder or yellower fire | `[1, 1, 1]` | each channel |
| `fire_brightness` | `sixway` | multiplies the fire | 1 | yes |
| `fire_ramp` | `sixway` | recolours the fire, for blue or green explosions: `[[place, [r, g, b]], ...]`, places from 0 to 1 ([Recolouring the fire](#recolouring-the-fire)) | none | no |
| `smoke_lighting` | `sixway` | multiplies the light that the scene gives the smoke | 1 | yes |
| `color` | `sprite`, `flash`, `shockwave` | linear `[r, g, b]` that multiplies the image. Above 1 makes it glow brighter | `[1, 1, 1]` | each channel |
| `lens_flare` | `flash` | the flare's strength over time, `[[ms, strength], ...]`, or `false` for none. 1 is as bright as a sun's flare | a short peak at the start | the strengths |
| `image_group`, `frame` | `flash`, `shockwave` | the image to draw: its group and its number in the group, from 1 | none, frame 1 | no |
| `plane` | `shockwave` | `random`, or across an axis: `normal`, `forward`, `up` or `right` | `random` | |
| `linger` | all | keeps playing after the game ends the explosion ([Lingering](#lingering)) | `true` | no |
| `min_screen_px` | all | isn't drawn while it's narrower than this on screen, in pixels | 0 | no |

A key that a kind doesn't take is ignored, with a warning in the log.

### Lengths

`size`, `offset` and `spread` take a length, written in one of two ways:

| Length | Meaning |
|-|-|
| `{of: source, scale: S}` | `S` times the length of what blew up, or of the target that was hit: a craft's model, a component's mesh, a shot's model |
| `{metres: M}` | `M` metres |

`min_m` and `max_m` limit an `of: source` length. For hits, `metres` is
usually the better choice: the target's length says little about how big a
laser spark or a warhead blast should be.

The size that the game gives the explosion ([Size](#size)) isn't used. So
a capital ship's explosion doesn't have to be an eighth of its length, and
a hit on shields is only smaller if a rule makes it smaller (`shielded`,
see [Rules](#rules)).

### Where a layer is

A layer is placed where the game puts the explosion: a destroyed craft's
explosion at its centre, a hull explosion at a point of its hull, a hit at
the point that was hit. The effect has four axes, fixed when the
explosion starts:

| Axis | Meaning |
|-|-|
| `forward`, `up`, `right` | the orientation of what blew up, or of the target that was hit. Without one, the explosion's own |
| `normal` | the outward normal of the surface, for hits and hull explosions. Without one, `up` |

`offset` moves the layer along an axis, and `offset_m` moves it by a
vector. `spread` puts each copy at its own point. It's written
`{shape: SHAPE, ...a length}`, with these shapes:

| Shape | The point is |
|-|-|
| `sphere` (default) | inside a ball whose radius is the length |
| `shell` | on the surface of that ball |
| `disc` | inside a disc of that radius, across `along` (default `normal`) |
| `ring` | on the edge of that disc |
| `line` | on a line through the explosion along `along` (default `forward`), up to the length each way |
| `hull` | on the surface of the model of what blew up or was hit, posed as it was when the explosion started. The points are spread evenly over the model's area. It takes no length. For a hit or a hull explosion, the model is placed so that the point that was hit is at the explosion. Otherwise, the model's centre is at the explosion |

The points are random. With `even: true`, the copies are spread evenly
instead: at equal angles on a ring, as far apart as possible on a shell or
a sphere, and at equal steps on a line. The pattern is turned at random
for each explosion. `jitter_degrees` moves each copy off its place by up
to that angle. `even` and `jitter_degrees` have no effect on `hull`. When
the explosion has no source, or the source's model isn't loaded, a `hull`
spread puts all the copies at the explosion.

### How a layer moves

| `motion` | The layer |
|-|-|
| `object` (default) | follows the game's explosion. After the game ends the explosion, the layer keeps moving at the explosion's last speed |
| `still` | stays where it started |
| `{inherit, speed_m_per_s, direction, cone_degrees, drag_per_s, acceleration_m_per_s2}` | is thrown from where it starts. Its starting velocity is `speed_m_per_s` along `direction`, turned away from it by up to `cone_degrees`, plus `inherit` (0 to 1) times the explosion's velocity. `drag_per_s` slows it down: after `t` seconds, its speed is `e^(−drag_per_s·t)` times its starting speed. `acceleration_m_per_s2` is a constant acceleration, as a vector in the effect's axes. Each key is optional and 0 by default |

`direction` is `outward` (from the explosion through the copy's place, the
default), `random`, an axis (`normal`, `forward`, `up`, `right`), or a
vector `[x, y, z]` in the effect's axes.

Only the drawing moves: the game's explosion stays where the game puts it.

### Time

A layer starts `delay_ms` after the explosion. A six-way layer shows its
flipbook at `(time since the layer started) × speed + start_ms`, and ends
when the flipbook ends. A sprite plays its images at `frames_per_s`, or
once over `duration_ms`. A flash and a shockwave show for `duration_ms`.

### Lingering

The game ends an explosion when its time is up ([How long an explosion
lasts](#how-long-an-explosion-lasts)). A layer that is still playing then
lingers: it plays to its end, moving on from where the explosion was at
the explosion's last speed, and the effect keeps its light. With
`linger: false`, the layer stops when the game ends the explosion. A
looping layer always stops then.

### Randomness

An explosion's variant and its values from the ranges are worked out from
its slot and the moment it started. So it looks the same each time a film
plays, and on every computer in a multiplayer game. Sizes, lengths and
speeds are picked on a log scale, so `[0.5, 2]` is as likely to halve as to
double. A range for `count` gives a whole number. Each copy of a layer with
`count` picks its own values.

A bigger explosion should also play more slowly: a fireball 50 times wider
than a fighter's, played at the same speed, looks like a small one seen
close. `speed` can follow the size:

```yaml
speed: {reference_m: 40, follows_size: 0.5, times: [0.9, 1.1]}   # 4 times wider: half speed
```

A layer whose size is `reference_m` metres plays at speed 1, and a layer
`k` times larger plays at speed `k` to the power of `−follows_size`. A
`follows_size` of 0 turns this off, and 1 keeps the smoke moving at the
same speed in metres per second at any size. `times` is an optional extra
factor.

### Recolouring the fire

`fire_ramp` recolours the fire by how bright it is. The fire's brightness
divided by the flipbook's brightest fire gives a place from 0 to 1, which
picks a colour between the stops. The fire keeps its brightness. So the
hot core can stay white while the rest turns blue:

```yaml
fire_ramp: [[0, [0.1, 0.2, 1.0]], [0.6, [0.4, 0.7, 1.0]], [1, [1, 1, 1]]]
```

The ramp needs the flipbook's brightest fire (`fire_peak`), which
`volume_bake sixway` writes. Flipbooks baked by older versions don't have
it, so the ramp is ignored, with a warning in the log.

### The light

`light` gives the effect one light, at the explosion:

| Key | Meaning |
|-|-|
| `from: sixway` | the light that the flipbook of the effect's first six-way layer gives at that layer's time, scaled up with the layer's size. The default when the effect has a six-way layer |
| `from: volume` | the same from the effect's first volume layer. The default when it has a volume layer and no six-way layer |
| `from: curve` | `curve: [[ms, [r, g, b], power_w], ...]`: the linear colour and the power in watts at times after the explosion's start, interpolated in between, with no light after the last point. `radius_m` is the light's size, so a hull next to it gets soft light. `power_w_per_m` adds that many watts for each metre of the first layer's size, while the effect plays |
| `none` | no light. The default without a six-way or volume layer |
| `strength` | multiplies the light. Random |

Light from a flipbook or a volume follows the volume explosions'
brightness and light settings, like the light of the explosions in
`explosions.yaml`. Near the cockpit, an explosion's
light is dimmed (`point_lights.cockpit_explosion_light_scale`). An
effect's light doesn't light its own six-way layers: the fire's glow
already does.

### Volume layers

A volume is the explosion's smoke and fire in 3D. It looks right from
every side and from close up, while a six-way flipbook is a picture that
faces the camera. Volumes cost much more, so the game draws at most 64 at
once, for the nearest explosions that the views see. The other volume
layers draw their `fallback`, or the volume's flat flipbook
`volumes/NAME_flipbook.yaml` when they have no fallback. The fallback is
also drawn when the player turns volume explosions off
(`effects.volume_explosions`), and on the map and in the targeting
computer.

A volume plays forward at about the rate it was baked at. `start_ms` and a
`speed` up to 1 work; with a faster speed, a frame can show late. The
settings of six-way layers (tints, fire, mirror) don't change a volume.
The player's `effects.volume_explosion_size` makes the volumes larger or
smaller.

A volume's smoke hides a six-way layer behind it. A six-way layer in front
of a volume is drawn over it.

### In the map and the targeting computer

The map and the targeting computer draw the six-way, sprite and flash
layers, and the volume layers' fallbacks, with a fixed light from the upper
left. They don't draw shockwaves, and the effects' lights don't light
them.

## Rules

`explosion_effects.yaml` also says which effect each explosion gets, by its
cause:

```yaml
rules:
  craft_destroyed:
    default: fighter_blast
    genus: {starship: capital_blast, platform: capital_blast, transport: medium_blast}
    type: {tie_fighter: tie_blast}
  hull_explosion: hull_burst
  warhead_hit:
    default: warhead_blast
    shielded: warhead_on_shields
    weapon: {torpedo: torpedo_blast, heavy_rocket: rocket_blast}
  laser_spark: hull_spark
  dying_fragment: none
```

Each key is a cause ([Explosion causes](reference/explosion_causes.md)). A
rule is an effect's name, or a map with these keys:

| Key | Meaning |
|-|-|
| `default` | the effect for this cause |
| `genus` | effects by the genus of what blew up or was hit |
| `type` | effects by its object type |
| `weapon` | effects by the weapon of a hit or a detonation |
| `shielded` | for a hit on a target that still had shields: an effect's name, or a map with `default`, `genus`, `type` and `weapon` |
| `unplaced` | `false` to not draw the explosions that the game couldn't make because no slot was free ([Explosions without a slot](#explosions-without-a-slot)). Default `true` |

A rule tries `weapon` first, then `type`, then `genus`, then `default`.
For a hit on shields, it tries the `shielded` part first. `none` draws
nothing for the explosion, but the explosion still happens in the game.

The names of genera, object types and weapons are those of the mod files
([Object types](reference/object_types.md), [Weapons](reference/weapons.md)).
When a mod renames an object type, its rules use the new name.

An explosion that no rule gives an effect is drawn as it is without the
effect files: by [explosions.yaml](#explosionsyaml), or with the sprites.

### Explosions without a slot

A region has 32 explosion slots by default. When they're full, the game
doesn't make an explosion: a dying capital ship, for example, tries to make
far more hull explosions than it has slots for. The effects still draw
these explosions, as if they had already ended: their layers play to
their end where the explosions would have been. `unplaced: false` turns
this off for a cause.

## How long an explosion lasts

The effects don't change how long the game's explosions last yet. The
game ends an explosion after the last image of its image group, one image
per 64 ms step. For a group that `explosions.yaml` draws with a six-way
flipbook, the explosion lasts the flipbook's duration divided by its
`speed`. A layer that plays longer lingers ([Lingering](#lingering)).

The game uses this time in its simulation: it decides when explosion slots
become free, and so which later explosions happen and do their splash
damage. A
homing warhead fired at a craft that blew up flies around its explosion
until the explosion ends, then detonates. A film or a multiplayer game
plays correctly only with the same mod.

## explosions.yaml

```yaml
groups:
  2000: {sixway: explosion001, scale: 3.5, speed: 0.5}
  2001: {volume: explosion001, scale: 3.5}
  3000: {sixway: explosion001, scale: 0.45, speed: 0.5}
```

Each key is an image group: 2000 to 2006, or 3000. Each group has these
keys:

| Key | Meaning |
|-|-|
| `sixway` | The name of a six-way flipbook, `<name>_sixway.yaml` in `flight/explosions/`. |
| `volume` | The name of a volume, `<name>.volume` and `<name>.yaml` in `flight/explosions/`. Letters, digits, `_` and `-`. |
| `scale` | How large the explosion is (see [Size](#size)). Above 0, and at most 1000. |
| `speed` | For a six-way flipbook: how fast it plays, 1 as baked. |

A group has `sixway` or `volume`. Several groups can use the same flipbook
or volume, and the game loads it once.

A group drawn as a six-way flipbook lasts as long as the flipbook plays:
its duration over `speed`, at most 255 steps of 64 ms. A group drawn as a
volume lasts as long as its volume's flat flipbook, one picture per step.

A group that isn't in the file keeps the mod's sprites. To keep sprites
for every explosion, leave the file out.

If `explosions.yaml` has a mistake, or a volume in it has no flipbook, the
game stops with an error that names the file.

## Size

When the game creates an explosion, it gives it a size, called its extent.
`explosions.yaml` and the sprites use it; the effects don't (see
[Lengths](#lengths)). The extent depends on what the explosion is:

| Explosion | Extent |
|-|-|
| A fighter blows up | the length of its model |
| A utility craft, buoy, pilot or emplacement blows up | a quarter of the length of its model |
| A transport, freighter, container, starship or station blows up | an eighth of the length of its model |
| Rubble blows up | half the length of its model |
| A part that broke off a craft blows up | 0: no sprite is drawn |
| A capital ship breaks up (group 2006) | the length of its model, shared between the 1 to 4 explosions along it |
| A component of a craft is destroyed | the length of the component |
| A damaged hull explodes in places | a sixteenth of the length of the craft |
| A warhead hits a craft | a fixed size, half of it when the target still has shields |
| A laser hits a hull without shields (group 3000) | a fixed size, about two thirds of a warhead's |
| The Death Star's reactor explodes | 36 explosions that grow from 0 to about 7000, and two of group 2006 much larger |

The length of a model is the longest side of its bounding box.

The largest box that the volume's or the flipbook's smoke fills during the
explosion is `scale` times the extent. So a fighter's explosion with a
scale of 3.5 is 3.5 times as long as the fighter. A volume's flat flipbook
is drawn at the same size as the volume.

A scale of 3.5 for the explosions and 0.45 for the sparks gives about the
same sizes as the sprites of X-Wing Alliance Upgrade.

The player can also make all the volumes larger or smaller with the
`effects.volume_explosion_size` setting. This doesn't change the sprites.

The `explosions` section of `flight/flight.yaml` can make the explosions
of destroyed craft stop moving. See [Flight](flight.md#explosions).

## A volume's flat flipbook

The game shows a volume's flat flipbook instead of the volume:

- when the player turns volume explosions off (`effects.volume_explosions`
  in the settings, or Effects > Explosions in the debug menu);
- past the 64 volumes that the game draws at once;
- on the map and in the targeting computer.

The flipbook shows the volume from one side, lit by a sun from the upper
left. Each sprite is as bright as its volume. When the player makes the
volumes brighter or darker with `effects.volume_explosion_authored_ev100`,
the sprites follow.

`volume_bake flipbook` makes a volume's flipbook and adds groups to
`explosions.yaml`:

```sh
volume_bake flipbook <mod>/flight/explosions explosion001 2000:3.5 2001:3.5 3000:0.45
```

The first two arguments are the folder and the name of the volume. Each
group after them is `<group>:<scale>`. The command keeps the groups that
are already in `explosions.yaml`. Run it again for each volume. When you
change only a scale, you can edit `explosions.yaml` instead. For a volume
that only effects use, run it in `flight/effects/volumes/` without groups.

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

The log lists the mistakes in `explosion_effects.yaml`, with their lines,
and how many effects, rules, flipbooks and volumes the game loaded.

In the debug menu, the Explosions window (Effects > Explosions) lists the
explosions of the camera's region with their cause, their effect and
variant, and the part of the rule that picked it. It also counts the
effects drawn, those lingering, the sprites of the frame, and the copies
left out because a limit was reached.

Turn volume explosions on in the settings (`effects.volume_explosions:
true`), or in the debug menu under Effects > Explosions.

If the mod has volumes in `flight/explosions/` but no `explosions.yaml`,
the game can still draw them, for tests: every explosion of the groups 2000
to 2006 then picks one of the volumes, at the size of the mod's sprites.
Ship an `explosions.yaml` with your mod.
