# Effects

A mod changes how the HD renderer draws explosions with its effect file,
`flight/effects/effects.yaml`. It has named effects, made of
layers such as six-way and flat flipbooks, volumes, flashes,
shockwaves and particles, and rules that pick an effect for each explosion
from what caused it: a destroyed craft, a warhead hit, a hull explosion of
a dying ship, and so on. An effect also decides how long the game keeps its
explosion. See [Effects](#effects), [Rules](#rules) and [How long an
explosion lasts](#how-long-an-explosion-lasts). A craft can also get an
effect while it dies ([A craft's death](#a-crafts-death)). The particles'
emitters are in the same file ([Particles](#particles)).

The HD renderer draws every explosion with an effect: the mod's, or one of
OpenXWA's stock effects ([Stock effects](#stock-effects)). The classic
renderer always draws the original sprites.

## Files

| File | What it is |
|-|-|
| `flight/effects/effects.yaml` | the effects, the emitters of their particles, the lights, and the rules |
| `flight/effects/flipbooks/<name>.yaml` and its textures | the flipbooks that the layers and the particles show: six-way flipbooks ([Making a six-way flipbook](#making-a-six-way-flipbook)) and flat flipbooks ([Making a flat flipbook](#making-a-flat-flipbook)) |
| `flight/effects/volumes/<name>.volume`, `<name>.yaml` | the explosion volumes that the effects use |
| `flight/effects/volumes/<name>_flipbook.yaml` and its textures | a volume's own flipbook, a flat flipbook drawn when the volume isn't ([A volume's flipbook](#a-volumes-flipbook)) |

Six-way and flat flipbooks are in the same folder, so they can't have the
same name.

`flight/effects/` also holds the libraries of animated materials and the
hull surface effects, `surface_effects.yaml` ([Materials](materials.md)),
so a library can't be named `effects`, `surface_effects`, `flipbooks` or
`volumes`.

`effect_bake sixway-flipbook` makes a six-way flipbook from an EmberGen
simulation ([Making a six-way flipbook](#making-a-six-way-flipbook)), and
`effect_bake flipbook` makes a flat flipbook from PNG pictures or an
EmberGen export ([Making a flat flipbook](#making-a-flat-flipbook)).
`effect_bake pack` makes a volume; this page doesn't cover it yet.
[Tools](tools.md) says where to find `effect_bake`.

### Stock effects

OpenXWA's stock effects are in
`resources/remaster/effects/effects.yaml`, in the same format.
They make the explosions look like the original game's: the same images,
sizes, lights and lens flares, and the same timing. There's one
difference: when a part that broke off a craft blows up, the original game
draws nothing, because it gives the explosion a size of 0. The stock
`part` effect draws it as long as the part.

A dying craft gets the stock `wreck_flames` effect, from the stock `dying`
rule: the original's flames (group 2008) at the craft's centre, one sprite
for each fuselage mesh, on 3 dying craft in 8. A model without a fuselage
mesh gets no flames. The other 5 dying craft in 8 trail the original's
smoke ([A craft's death](#a-crafts-death)).

The stock effects also draw the original game's particles, such as sparks,
debris, smoke and burning fragments, with the original's values and odds
([Stock emitters](#stock-emitters)). A mod's effect that replaces a stock
effect replaces its particles too: copy the stock effect's `particles`
layers into it to keep them.

The warheads' trails are ribbon layers of the stock effects that the
`launched` rule gives the warheads ([Ribbons](#ribbons)).

The stock effects are a good place to start: copy an effect into the mod's
file under the same name, and the mod's effect replaces the stock one.

The stock effects follow the mod's images. Their sizes are per pixel of
the images (`per_pixel`, see [Lengths](#lengths)), so a mod whose atlas
gives a group bigger images gets bigger explosions, as in the original
game.

A mod only needs rules for the explosions it changes: the stock rules
still apply to the others ([Rules](#rules)).

## Effects

```yaml
effects:
  fighter_blast:
    light: {from: flipbook, strength: 1.0}
    layers:
      - flipbook: explosion001
        size: {of: source, scale: [3.0, 4.0]}   # 3 to 4 times the fighter's length
        speed: [0.45, 0.55]
        mirror: random
      - flash: {image_group: 1000, frame: 3, color: [4, 3, 2], duration_ms: 150, fade_out_ms: 100}
        size: {of: source, scale: 3}

  capital_blast:
    layers:
      - flipbook: explosion001
        size: {of: source, scale: 0.5, max_m: 900}
      - flipbook: explosion001                  # extra fireballs, thrown out
        count: [3, 5]
        size: {of: source, scale: [0.08, 0.15], min_m: 40}
        spread: {shape: shell, of: source, scale: 0.2, even: true, jitter_degrees: 20}
        delay_ms: [0, 900]
        motion: {inherit: 1, speed_m_per_s: [20, 40], drag_per_s: 0.5}
      - shockwave: {image_group: 1000, frame: 3, plane: random, duration_ms: 1500}
        size: {start: {metres: 0}, end: {of: source, scale: 2}}

  hull_burst:
    variants:                                   # one is picked for each explosion
      - {weight: 2, layers: [{flipbook: small_blast_a, size: {of: source, scale: 0.2}}]}
      - {weight: 1, layers: [{flipbook: small_blast_b, size: {of: source, scale: 0.2}}]}
```

An effect has either `layers` or `variants`, a list of `{weight, layers}`.
Each explosion picks one variant, and variants with more weight are picked
more often. An effect can also have a `light` ([The light](#the-light)),
and a `lifetime_ms`, how long the game keeps the explosion ([How long an
explosion lasts](#how-long-an-explosion-lasts)). A variant can have its
own `light`, which replaces the effect's.

Effect names are lower-case letters, digits and `_`.

### Layer kinds

Each layer has one of these keys, which says what it draws:

| Kind | What it draws | What its `size` is |
|-|-|-|
| `flipbook: NAME` | the flipbook `flipbooks/NAME.yaml`: a six-way flipbook, lit by the scene, or a flat flipbook, unlit, as it was baked | the largest side of what it shows (see below) |
| `flipbook: GROUP` | the images of an image group, unlit, glowing, from the mod's atlas, a mission's own art, or the original game | the width of the group's widest image. The other images keep their width relative to it |
| `volume: NAME` | the volume `volumes/NAME.volume`, lit by the scene, with a fallback for when it isn't drawn ([Volume layers](#volume-layers)) | the largest box of its smoke over its life |
| `flash` | a lens flare at the explosion, and an image if it has `image_group` | its image's width |
| `shockwave` | a flat ring fixed in the world, in a plane, growing from `size.start` to `size.end` | its width |
| `particles: NAME` | the particles of the emitter `NAME` of the file's `emitters` ([Particles](#particles)) | it has no `size`: the emitter gives its particles theirs |
| `ribbon` | a strip of an image along the layer's path as it moves, such as a warhead's trail ([Ribbons](#ribbons)) | its width: a length, or `{start, end}`, its width when a point is made and when it dies |

A flash, a shockwave or a ribbon can have its other keys in its own map, as
in the example, or next to it in the layer.

Whether a flipbook layer is lit depends only on how its flipbook was baked
([Making a six-way flipbook](#making-a-six-way-flipbook), [Making a flat
flipbook](#making-a-flat-flipbook)). When the file is missing or can't be
read, the layer is left out, with a warning in the log.

A flipbook layer's `size` is the largest side of what it shows, in the
frame where it's largest:

- a six-way flipbook: the box around its smoke;
- a flat flipbook: the box around its visible pixels, which the bake
  measures (`box_px` in the file). The empty margins around the pictures
  don't count, so a flat flipbook with `size: {metres: 20}` shows an
  explosion 20 m across at its largest;
- an image group: the width of its widest image.

With `per_pixel` ([Lengths](#lengths)), the size of a flat flipbook or an
image group is a length per pixel of its pictures instead.

Flipbook layers, flashes' images, shockwaves and volumes' own flipbooks
are drawn together, from the nearest to the farthest, so they hide each
other. A picture's opacity hides what's behind it, as smoke does, and
anything in front of its plane hides it.

A layer can also be a list of variants, of which each explosion draws one
([Randomness](#randomness)).

### Layer keys

A key marked "random" can be a range, `[low, high]`. Each explosion then
picks its own value, and keeps it for its whole life
([Randomness](#randomness)).

| Key | Kinds | Meaning | Default | Random |
|-|-|-|-|-|
| `size` | all but `particles` | a length ([Lengths](#lengths)); for a shockwave, `{start, end}`, two lengths; for a ribbon, a length or `{start, end}` | needed, except for a flash without an image | yes |
| `count` | all | how many copies of the layer, or `{per_mesh: TYPE}`: one copy for each mesh of that type in the source's model, such as `fuselage` or `engine` ([mesh types](reference/model_values.md#mesh-types)). The copies aren't placed on those meshes: `spread` places them | 1 | yes, as a number |
| `offset` | all | moves the layer along an axis, or toward the camera: `{along: AXIS, metres: M}`, or a length `of: source` ([Where a layer is](#where-a-layer-is)) | none | yes |
| `offset_m` | all | moves the layer by `[x, y, z]` metres in the effect's axes: +X right, +Y up, +Z forward | none | no |
| `spread` | all | puts each copy at its own point ([Where a layer is](#where-a-layer-is)) | none | yes |
| `motion` | all | how the layer moves ([How a layer moves](#how-a-layer-moves)) | `object` | yes |
| `delay_ms` | all | when the layer starts, after the explosion | 0 | yes |
| `speed` | `flipbook`, `volume` | how fast it plays: a number, or `{reference_m, follows_size, times}` ([Randomness](#randomness)). Volumes only play well up to 1 | 1 | yes |
| `start_ms` | `flipbook`, `volume` | how far into its flipbook or volume it starts. Not for an image group | 0 | yes |
| `frames_per_s` | `flipbook` (image groups only) | how fast the group's images play. Without it, they play once over `duration_ms`. A six-way or flat flipbook uses `speed` instead | none | yes |
| `loop` | `flipbook` | `true` starts it again when it ends. A six-way or flat flipbook can also loop over a stretch: `{from_ms, to_ms, blend_ms}` ([Looping layers](#looping-layers)) | `false` | no |
| `duration_ms` | `flipbook` (image groups only), `flash`, `shockwave` | how long it shows. An image group needs it or `frames_per_s` | needed for a flash and a shockwave | yes |
| `lifetime_ms` | `ribbon` | how long each point of the ribbon lives | needed | yes |
| `repeat` | `ribbon` | how many times the image repeats over a point's life | 1 | no |
| `fade_in_ms`, `fade_out_ms` | all | how long the opacity takes to rise from 0 at the start, and to fall to 0 at the end. For a ribbon, the start and the end of each point's life | 0 | yes |
| `opacity` | all | multiplies the opacity | 1 | yes |
| `roll` | `flipbook`, `flash` | the starting roll, in degrees, or `random`. 0 is upright on screen | `random` | yes |
| `roll_rate_degrees` | `flipbook`, `flash` | turns it on screen, in degrees per second | 0 | yes |
| `mirror` | `flipbook` | `true`, `false` or `random`: flips the picture left to right. A six-way flipbook's lighting is flipped too | `false` | |
| `rotation` | `volume` | `random`, or `{along: AXIS}` to point the volume's up along one of the effect's axes | `random` | |
| `fallback` | `volume` | a layer drawn when the volume isn't | the volume's own flipbook | no |
| `smoke_tint` | `flipbook` (six-way only) | `[r, g, b]`, multiplies the smoke's colour, for black soot or green smoke | `[1, 1, 1]` | each channel |
| `fire_tint` | `flipbook` (six-way only) | `[r, g, b]`, multiplies the fire's colour, for a redder or yellower fire | `[1, 1, 1]` | each channel |
| `fire_brightness` | `flipbook` (six-way only) | multiplies the fire | 1 | yes |
| `fire_ramp` | `flipbook` (six-way only) | recolours the fire, for blue or green explosions: `[[place, [r, g, b]], ...]`, places from 0 to 1 ([Recolouring the fire](#recolouring-the-fire)) | none | no |
| `smoke_lighting` | `flipbook` (six-way only) | multiplies the light that the scene gives the smoke | 1 | yes |
| `color` | `flipbook` (flat flipbooks and image groups only), `flash`, `shockwave`, `ribbon` | linear `[r, g, b]` that multiplies the image. Above 1 makes it glow brighter | `[1, 1, 1]` | each channel |
| `lens_flare` | `flash` | the flare's strength over time, `[[ms, strength], ...]`, or `false` for none. 1 is as bright as a sun's flare | a short peak at the start | the strengths |
| `image_group`, `frame` | `flash`, `shockwave`, `ribbon` | the image to draw: its group and its number in the group, from 1. A shockwave and a ribbon need it | none, frame 1 | no |
| `plane` | `shockwave` | `random`, or across an axis: `normal`, `forward`, `up` or `right` | `random` | |
| `linger` | all | keeps playing after the game ends the explosion ([Lingering](#lingering)) | `true` | no |
| `min_screen_px` | all | isn't drawn while it's narrower than this on screen, in pixels | 0 | no |
| `min_distance` | `flipbook`, `flash` | a length. When the camera is closer than this, the layer stops getting bigger on screen, so it doesn't fill the screen | none | yes |
| `max_distance_m` | `flash` | no lens flare when the flash is farther from the camera than this | none | no |
| `emitter` | `particles` | emitter and particle keys that replace the emitter's for this layer only ([Particles](#particles)) | none | as those keys |
| `when` | all | draws the layer only when facts about the explosion hold, each `true` or `false`: `object`, the game made an explosion object ([Dropped explosions](#dropped-explosions)); `surface`, the game found the face of the model where it happened, with its normal (false for a hit on the model's box, which is nearly every hit on a fighter); `hull_mark`, the hit left a new mark on the hull. `{object: true, surface: false}` needs both. The effects that a dying craft starts, and the events without an explosion, have no object | none | no |

A key that a layer doesn't take, such as `color` on a six-way flipbook
layer, is ignored with a warning in the log.
`min_screen_px`, `roll`, `roll_rate_degrees` and `min_distance` don't apply
to a `particles` layer: its emitter has keys of its own.

### Lengths

`size`, `offset` and `spread` take a length, written in one of two ways:

| Length | Meaning |
|-|-|
| `{of: source, scale: S}` | `S` times the length of what blew up, or of the target that was hit: a craft's model, a component's mesh, a shot's model |
| `{metres: M}` | `M` metres |

`min_m` and `max_m` limit an `of: source` length. For hits, `metres` is
usually the better choice: the target's length says little about how big a
laser spark or a warhead blast should be.

Two more keys change a length:

- `shared: true`, with `of: source`, divides the source's length by the
  number of explosions in the series. Only a dying ship's breakup cloud
  comes in a series: 1 to 4 explosions along the ship, or 6 for the Super
  Star Destroyer. With `scale: 1`, the cloud is as long as the ship.
- `per_pixel: true`, only in the `size` of a flat flipbook or an image
  group, makes it a length per pixel of the pictures. An image group's
  pictures have the size its atlas gives them ([Images](images.md)), so
  bigger images in a mod's atlas draw bigger.
  A `speed` that follows the size ([Randomness](#randomness)) and the
  light's `power_w_per_m` use the length before it's multiplied by the
  pixels.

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
vector. `{along: camera, ...}` moves the layer toward the camera instead,
on every frame, but never past the camera. Use it to show an explosion in
front of the hull it's on: the stock breakup cloud is moved half the
ship's length toward the camera. `spread` puts each copy at its own point. It's written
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
| `source` | stays on what blew up or was hit, at the place where the explosion was made, and moves and turns with it. A hull explosion stays on the dying ship instead of being left behind, and a hit stays on the craft that was hit. When that object is gone, the layer moves on at its last speed. Without a source, such as a destroyed craft's own explosion, it's the same as `object` |
| `{inherit, speed_m_per_s, direction, cone_degrees, drag_per_s, acceleration_m_per_s2}` | is thrown from where it starts. Its starting velocity is `speed_m_per_s` along `direction`, turned away from it by up to `cone_degrees`, plus `inherit` (0 to 1) times the explosion's velocity. `drag_per_s` slows it down: after `t` seconds, its speed is `e^(−drag_per_s·t)` times its starting speed. `acceleration_m_per_s2` is a constant acceleration, as a vector in the effect's axes. Each key is optional and 0 by default |

`direction` is `outward` (from the explosion through the copy's place, the
default), `random`, an axis (`normal`, `forward`, `up`, `right`), or a
vector `[x, y, z]` in the effect's axes.

Only the drawing moves: the game's explosion stays where the game puts it.

### Time

A layer starts `delay_ms` after the explosion. A layer of a six-way or
flat flipbook shows the flipbook at
`(time since the layer started) × speed + start_ms`, and ends when the
flipbook ends. A flipbook has its own times, so `frames_per_s` and
`duration_ms` are ignored on it, with a warning in the log. A layer of an
image group plays its images at `frames_per_s`, or once over
`duration_ms`. A flash and a shockwave show for `duration_ms`.

### Looping layers

A flipbook layer with `loop` plays a stretch of its flipbook over and
over, for fires and smoke that last:

```yaml
loop: true                                          # the whole flipbook
loop: {from_ms: 1200, to_ms: 2900}                  # from 1.2 s to 2.9 s of the flipbook
loop: {from_ms: 1200, to_ms: 2900, blend_ms: 500}   # 1.2 s to 2.9 s, blended over the last 500 ms
```

The times are flipbook times, like `start_ms`. `from_ms` defaults to 0
and `to_ms` to the flipbook's end. When the layer reaches `to_ms`, it goes
back to `from_ms`. A layer that starts before `from_ms` plays from its
start to `to_ms` once, then loops. A layer of an image group only takes
`loop: true`, which plays its images again after the last.

A flipbook only stores the motion from each of its frames to the next, so
it has no motion from the loop's end back to its start. How the jump looks
depends on `blend_ms`:

- Without `blend_ms`, from the last frame that the flipbook stores before
  `to_ms` until `to_ms`, the layer cross-fades to the frame at `from_ms`.
  `from_ms` is moved to the nearest stored frame. This costs nothing
  extra, and it's for flipbooks made to loop: their end already looks like
  their start, so the short fade hides the jump. On a flipbook that isn't
  made to loop, it shows as a quick cross-fade between two different
  pictures.
- With `blend_ms`, over the loop's last `blend_ms` the layer fades toward
  the picture one loop length earlier, so that at `to_ms` it shows exactly
  the picture at `from_ms`. Any stretch of any flipbook then loops without
  a seam. The fade uses the part of the flipbook just before `from_ms`, so
  `blend_ms` can't be longer than `from_ms`, nor than the loop: a longer
  one is cut, with a warning in the log. While it fades, the layer costs
  more to draw: about 1.5 times as much for a six-way flipbook.

Pick a stretch where the explosion has settled into fire or smoke: a
stretch from the start of an explosion loops its blast. A six-way
flipbook's light loops with it.

A looping layer never ends by itself. It stops when the game ends the
explosion, or when a dying craft blows up. An effect whose layers all loop
needs a `lifetime_ms` ([How long an explosion lasts](#how-long-an-explosion-lasts)).

### Lingering

The game ends an explosion when its time is up ([How long an explosion
lasts](#how-long-an-explosion-lasts)). A layer that is still playing then
lingers: it plays to its end, moving on from where the explosion was at
the explosion's last speed, and the effect keeps its light. With
`linger: false`, the layer stops when the game ends the explosion. A
looping layer always stops then.

### Randomness

An explosion's variant and the values it picks in the ranges depend only
on which explosion it is and when it started. So it looks the same each
time a film plays, and on every computer in a multiplayer game. Sizes, lengths and
speeds are picked on a log scale, so `[0.5, 2]` is as likely to halve as to
double. A range for `count` gives a whole number. Each copy of a layer with
`count` picks its own values.

A layer can be a list of variants too. Each explosion draws one of them,
picked by weight, independently of the effect's variant and of the other
such layers. So an effect can pick its fireball and, on its own, its
particles:

```yaml
      - when: {object: true}
        variants:
          - {weight: 1, layers: [{particles: burning_fragment, motion: source}]}
          - {weight: 10, layers: [{particles: embers, motion: source}]}
          - {weight: 5, layers: [{particles: breach_fire, motion: source}]}
```

Such a layer takes `variants` and `when`. Its variants take `weight` and
`layers`, and their layers can be lists of variants in turn.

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
`effect_bake sixway-flipbook` writes. Flipbooks baked by older versions
don't have it, so the ramp is ignored, with a warning in the log.

### The light

`light` gives the effect one light, at the explosion. A variant's own
`light` takes the same values:

| Value | Meaning |
|-|-|
| a light's name | a light of the `lights` section ([Lights](#lights)) |
| `none` | no light. The default without a six-way flipbook layer or a volume layer |
| `{from: flipbook}` | the light that the effect's first six-way flipbook layer gives at its time, scaled up with its size. The default when the effect has a six-way flipbook layer. Flat flipbooks and image groups give no light |
| `{from: volume}` | the same from the effect's first volume layer. The default when it has a volume layer and no six-way flipbook layer |
| `{from: curve, ...}` | a light of its own from a curve, with the keys `curve`, `power_w_per_m` and `radius_m` of a light ([Lights](#lights)) |
| `{from: NAME}` | the light of the `lights` section named `NAME` |

`strength` multiplies the light, and can be random:
`light: {from: hull_fire, strength: [0.8, 1.2]}`. Without `from`, as in
`light: {strength: 2}`, it changes the default light.

Light from a six-way flipbook or a volume follows the player's brightness
and light settings for them (`effects.lit_explosion_authored_ev100` and
`effects.lit_explosion_light`). An effect's light doesn't light its
own six-way flipbook layers: the fire's glow already does.

### Volume layers

A volume is the explosion's smoke and fire in 3D. It looks right from
every side and from close up, while a six-way flipbook is a picture that
faces the camera. Volumes cost much more, so the game draws at most 64 at
once, for the nearest explosions that the views see. The other volume
layers draw their `fallback`, or the volume's own flipbook when they have
no fallback ([A volume's flipbook](#a-volumes-flipbook)).
The fallback is also drawn when the player turns volume explosions off
(`effects.volume_explosions`), and on the map and in the targeting
computer.

A volume plays forward at about the rate it was baked at. `start_ms` and a
`speed` up to 1 work; with a faster speed, a frame can show late. The
settings of six-way flipbooks (tints, fire, mirror) don't change a volume.
The player's `effects.volume_explosion_size` makes the volumes larger or
smaller.

A volume's smoke hides a flipbook layer behind it. A flipbook layer in
front of a volume is drawn over it.

### In the map and the targeting computer

The map and the targeting computer draw the flipbook and flash layers,
the volume layers' fallbacks, the particles and the ribbons, but not the
shockwaves. The targeting computer only draws the ribbons of its target and
of the warheads it shows. A fixed light from the upper left lights the
six-way flipbooks of the layers and the particles. The effects' lights
don't, except the lights of the emitters on the targeting computer's
target. There's no glow, so a `color` above 1 is scaled down until its
brightest channel is 1.

## Particles

A `particles` layer places an emitter. The emitter makes particles: small
pictures that are born, fly on their own and fade, such as puffs of smoke,
sparks and embers. Emitters are defined in the `emitters` section of
`effects.yaml`, next to `effects` and `rules`:

```yaml
effects:
  burst_with_trails:
    lifetime_ms: 1500                    # the game's explosion; the smoke lingers after it
    layers:
      - flipbook: core_blast
        size: {of: source, scale: 2.5}
      - particles: smoke_trail
        count: 4
        spread: {shape: shell, metres: 2, even: true, jitter_degrees: 25}
        motion: {direction: outward, speed_m_per_s: [40, 70], drag_per_s: 1.2}
        delay_ms: [0, 60]

emitters:
  smoke_trail:
    look: {flipbook: smoke_puff}
    rate_per_m: 0.5                      # a puff every 2 m it travels
    emit_ms: 1200
    inherit_velocity: 0.1
    lifetime_ms: [1500, 2500]
    size_m: {start: 1.5, end: 6}
    opacity: {start: 0.7, end: 0}
    drag_per_s: 0.5
```

The effect throws four emitters out from the explosion, as far apart as
they can be. Each one leaves a puff of smoke every 2 m for 1.2 s, and the
puffs grow and fade. The drag slows the emitters down, so the trails curve
to a stop.

A `particles` layer takes the layer keys `count`, `offset`, `offset_m`,
`spread`, `motion`, `delay_ms`, `fade_in_ms`, `fade_out_ms`, `opacity`,
`linger` and `when`. A thrown layer's emitter flies, and leaves its
particles along its path. `opacity` and the fades multiply the opacity of
the particles born then. `emitter` changes the emitter for this layer only,
with any of its keys:

```yaml
      - particles: breach_fire
        emitter: {lifetime_ms: 800, emit_ms: 300}
```

A mod's emitter replaces the stock emitter with the same name, as an
effect does. A layer's `emitter` keys apply on top of the emitter with
that name, whether it's the mod's or the stock one. Emitter names are
lower-case letters, digits and `_`.

### Looks

`look` is what each particle shows:

| Look | What it shows |
|-|-|
| `{flipbook: NAME}` | the flipbook `flipbooks/NAME.yaml`: a six-way flipbook, lit by the scene, or a flat flipbook, unlit, depending on how it was baked |
| `{flipbook: GROUP}` | the images of an image group, unlit, from the mod's atlas, a mission's own art, or the original game, as the flight view draws them |
| `none` | nothing: the particles only carry their trails |

A list of up to 8 names or groups, such as
`{flipbook: [4000, 4001, 4002, 4003]}`, gives each copy of the layer one of
them, picked at random. All the copies' particles share the emitter's other
keys. The choices must all be six-way flipbooks, or all flat flipbooks and
image groups. The first choice decides: a choice of the other kind is left
out, with a warning in the log.

A look of six-way flipbooks also takes `smoke_tint`, `fire_tint`,
`fire_ramp`, `smoke_lighting` and `mirror`, as a six-way flipbook layer
does, and a look of flat flipbooks or image groups takes `mirror`. Both
take `loop`: `true` plays the look again after its end, and a six-way or
flat flipbook can also loop over a stretch, `{from_ms, to_ms}`, without a
blend ([Looping layers](#looping-layers)).
These are the same for all the emitter's particles; they aren't random.

A mod's atlas of an image group that the effects show must have BC7 sRGB
pages, which `xwa_image_cook` writes ([Images](images.md)).

Particles of both kinds are sorted together and hide each other. Each
pixel of a particle is faded by the fog and by the smoke of the six-way
flipbook and volume layers in front of it. The emitters have at most 256
different looks between them. Past that, the other emitters' particles
aren't drawn, with a warning in the log.

### Emitter keys

Directions and offsets are in the effect's axes ([Where a layer
is](#where-a-layer-is)), as model axes are: +Y up, +Z forward. A range
gives each copy of the layer its own value.

| Key | Meaning | Default |
|-|-|-|
| `look` | what each particle shows ([Looks](#looks)) | needed |
| `offset_m` | `[x, y, z]`, moves the emitter | `[0, 0, 0]` |
| `direction` | which way the particles leave: `[x, y, z]`, `normal`, or `random` | `random` |
| `cone_degrees` | the half angle of the cone around `direction` that they leave in; 180 is every direction. A pair `[a, b]` turns each one up to `a` up or down, then up to `b` sideways, as the original game's particles do | 180 |
| `spread` | where the particles are born around the emitter: `{shape: sphere or disc, ...a length}`, as a layer's `spread` | none |
| `burst` | particles born at once when the emitter starts | 0 |
| `even` | `true`: the burst leaves in directions spread evenly over the cone, as far apart as they can be, turned at random for each copy. `jitter_degrees` moves each off its place | `false` |
| `rate_per_s` | particles born each second while it emits | 0 |
| `rate_per_m` | particles born for each metre the emitter travels, on top of `rate_per_s`. A trail then has no gaps at any speed | 0 |
| `emit_ms` | how long it emits: a time, or `whole_life`, for as long as its effect lasts: until the game ends its explosion, until a dying craft blows up, while a craft drops chaff, or for an event without an explosion, while its source is there ([Effect causes](reference/effect_causes.md)) | `whole_life` |
| `max_alive` | at most this many of its particles alive at once; none are born while it's full | 100 |
| `inherit_velocity` | the share of the emitter's velocity that a particle starts with, 0 to 1 | 1 |
| `light` | a light at the emitter until its last particle dies: the name of a light of the `lights` section ([Lights](#lights)), such as `craft_damage`, a light of its own with the same keys, such as `{power_w: 400, fade: true}`, or `none`. In a particles layer's `emitter` keys, `none` turns off the emitter's light | none |

### Particle keys

A range gives each particle its own value.

| Key | Meaning | Default |
|-|-|-|
| `lifetime_ms` | how long a particle lives | 1000 |
| `birth_age_ms` | a particle is born this old, so that they don't all start their life together | 0 |
| `speed_m_per_s` | its starting speed along its direction | 0 |
| `birth_distance_m` | how far from the emitter it's born, along its direction | 0 |
| `drag_per_s` | slows it down: after `t` seconds, its speed is `e^(−drag_per_s·t)` of its starting speed, without the acceleration | 0 |
| `acceleration_m_per_s2` | `[x, y, z]`, a constant acceleration in the effect's axes, such as gravity | `[0, 0, 0]` |
| `size_m` | its size: the largest side of what it shows, as for a flipbook layer's `size` ([Layer kinds](#layer-kinds)). One number, or `{start, end, power}`, `start + (end − start) × f^power` with `f` from 0 at its birth to 1 at its death | 1 |
| `opacity` | one number, or `{start, end}`, linear over its life | 1 |
| `color` | looks of flat flipbooks and image groups: linear `[r, g, b]`, or `{start, end}`, that multiplies the picture. Above 1 makes it glow | `[1, 1, 1]` |
| `fire_brightness` | looks of six-way flipbooks: one number, or `{start, end}` | 1 |
| `roll` | its starting roll in degrees, or `random`. 0 is upright on screen | `random` |
| `roll_rate_degrees` | turns it, in degrees per second | 0 |
| `stretch_ms` | stretches it along its motion: its tail is where it was this long ago | 0 |
| `play` | how it plays its look: `life`, once over its life; `{life: S}`, that share of its look over its life, such as half of its pictures with 0.5; `{speed: S}`, a six-way or flat flipbook at that speed; `{frames_per_s: F}`, an image group's pictures at that rate. A form that doesn't fit the look plays it once over the particle's life, with a warning in the log | `life` |
| `trail` | an emitter that each particle carries: it starts with the particle, moves with it and stops when the particle dies, or after its own `emit_ms` | none |

A particle moves on its own once it's born, with its speed, drag and
acceleration. Its path is the same at any frame rate. An emitter that
moves leaves its particles along its path, each where the emitter was
when it was born.

A trail's particles don't carry trails of their own. A particle with a
`trail` and `look: none` only carries its trail, for debris that leaves
smoke:

```yaml
emitters:
  trail_carriers:
    look: none
    burst: 4
    even: true
    speed_m_per_s: [40, 70]
    drag_per_s: 1.2
    lifetime_ms: 1200
    trail: smoke_trail
```

### Stock emitters

The stock emitters are the original game's particle types. The stock
effects draw them where the original game makes them:

| Emitter | What it is | Where the stock effects draw it |
|-|-|-|
| `debris_chips` | 7 to 16 debris chips thrown out at once | hull explosions, hits on a hull, hull marks |
| `wreck_smoke` | grey smoke streaming behind a dying craft | `wreck_flames`, on the dying craft that have no flames |
| `cockpit_smoke` | faint smoke rising in the cockpit | `cockpit_hit` |
| `part_sparks` | sparks from a part that broke off, while it lasts | `part_detached` |
| `cockpit_sparks` | stretched sparks falling in the cockpit | `cockpit_hit` |
| `breach_fire` | a narrow jet of fire turning to smoke | hull explosions, hits on a hull, scrapes |
| `fighter_cloud` | a cloud of large puffs where a fighter blew up | `craft_fighter` |
| `hit_sparks` | large sparks at a hit point | hits on a model's box |
| `burning_fragment` | one burning fragment, yellow to black, with a trail | hull explosions, destroyed components, hits on a hull |
| `fragment_trail` | the trail of fire of a burning fragment | the trail of `burning_fragment` |
| `chaff` | cyan streaks behind a craft that drops chaff | `chaff` |
| `flare_glow` | a magenta glow trail behind a flare | `flare_launched` |

A mod's emitter with the same name replaces it everywhere: a new
`wreck_smoke`, for example, changes the smoke of every dying craft.

A hit seen from the cockpit (`cockpit_hit`) draws its particles in the
cockpit's space: they move with the cockpit, and only the cockpit view
shows them.

### Limits

- The game's particles are at most 65,536 alive at once. When there are
  more, a new particle takes the place of the oldest.
- A frame makes at most 8,192 particles, and at most 4,096 particles carry
  a trail at once. The Explosions window counts the ones left out.
- Emitters keep emitting while no view sees them, so the smoke is there
  when the camera turns. An emitter whose particles are born less than 2
  pixels wide on screen makes fewer of them, down to a tenth.
- An explosion that the game dropped ([Dropped
  explosions](#dropped-explosions)) only makes the particles of its
  emitters with an `emit_ms`, and the bursts of its emitters that emit for
  their explosion's whole life.

## Ribbons

A `ribbon` layer draws a strip of an image along the path of the layer as
it moves, such as the trail behind a warhead. The image's width goes across
the ribbon and its height along it. The ribbon faces the camera, and it
glows: the scene doesn't light it.

```yaml
effects:
  torpedo_launched:
    layers:
      - ribbon: {image_group: 21000, lifetime_ms: 500, repeat: 5,
                 size: {start: {metres: 0.38}, end: {metres: 0.095}}, fade_out_ms: 400}
        motion: source
        offset_m: [0, 0, -7.32]           # starts 7.32 m behind the warhead

rules:
  launched:
    weapon:
      torpedo: torpedo_launched
```

How a ribbon grows:

- It keeps a point every 8 ms where its layer is then. It keeps the same
  points at any frame rate, and it stops when the game's clock stops, as
  when a film is paused.
- It follows its layer, whatever its `motion`: on its source, with the
  explosion, or thrown, so a thrown ribbon draws its path. A `still` ribbon
  doesn't move, so it draws nothing.
- It grows for as long as its effect lasts, and with `motion: source`,
  while its source is there. Then it stops growing, and its points live to
  the end of their `lifetime_ms`. A warhead's trail stays behind its
  explosion and fades.
- Each point gets narrower or wider from `size.start` to `size.end` over its
  life, and its opacity rises over `fade_in_ms` and falls over the last
  `fade_out_ms`. The ribbon is cut where its oldest point dies.
- The image's height covers `lifetime_ms / repeat` of the ribbon, so the
  image moves with the ribbon's head, not with the world.
- The game's Missile Trails option hides the ribbons. The rest of an
  effect still draws.

The `launched` rule picks an effect for each warhead that's fired, by its
`weapon` ([Effect causes](reference/effect_causes.md)). A warhead's effect
can have any layers, such as particle smoke with `rate_per_m`, which looks
better than a ribbon for smoke because particles are lit by the scene.

The stock effects draw the original game's trails as ribbons: the same
images, lengths, widths and fades. They differ from the original's in three
ways: each point's width follows its own distance from the camera, so a
trail that points away from the camera gets narrower with the distance;
the ribbon doesn't get thinner at sharp turns; and its points don't depend
on the frame rate.

| Effect | Image group | `lifetime_ms` | Width, in metres | `repeat` |
|-|-|-|-|-|
| `torpedo_launched` | 21000 | 500 | 0.38 to 0.095 | 5 |
| `advanced_torpedo_launched` | 21015 | 500 | 0.38 to 0.76 | 1 |
| `missile_launched` | 21020 | 300 | 0.38 | 1 |
| `advanced_missile_launched` | 21025 | 300 | 0.38 to 0.76 | 1 |
| `heavy_rocket_launched` | 21020 | 700 | 1.09 to 1.90 | 1 |
| `mag_pulse_launched` | 21005 | 500 | 0.39 to 0.195 | 5 |
| `ion_pulse_launched` | 21010 | 400 | 0.38 to 0.19 | 5 |

Each starts 7.32 m behind its warhead, is white, and fades out over the
last 80% of a point's life. Space bombs have no stock trail, as in the
original game.

## Lights

The `lights` section of `effects.yaml`, next to `effects`, `emitters` and
`rules`, gives lights a name. Effects and emitters use a light by its name,
so they can share one. A mod's light replaces the stock light with the same
name, for the stock effects too.

```yaml
lights:
  hull_fire:
    color: [1, 0.5, 0.2]
    power_w: 20000
    radius_m: 0.5
    fade: true
  craft_damage:          # the stock light of sparks and fire on a hull: off
    power_w: 0

effects:
  big_hit:
    light: {from: hull_fire, strength: [0.8, 1.2]}
    layers:
      - flipbook: core_blast
        size: {metres: 12}

emitters:
  embers:
    light: hull_fire
    look: {flipbook: ember}
    lifetime_ms: [500, 900]
```

A light has `power_w` or `curve`, not both:

| Key | Meaning | Default |
|-|-|-|
| `power_w` | the power in watts, as for a Blender point light. 0 gives no light | |
| `color` | with `power_w`: the linear colour | `[1, 1, 0.522522]`, the original game's colour for these lights |
| `fade` | with `power_w`: `true` dims the light to nothing by the time it ends | `false` |
| `curve` | `[[ms, [r, g, b], power_w], ...]`: the linear colour and the power in watts at times after the light starts, interpolated in between, with no light after the last point | |
| `power_w_per_m` | with `curve`: adds that many watts for each metre of the effect's first layer's size | 0 |
| `radius_m` | the light's size: a hull next to a larger light gets softer light | 0 |

An effect's light starts with the effect. Without a curve, it ends when the
effect's last layer ends. An emitter's light starts with the emitter, and
ends when the emitter's last particle dies.

While the cockpit is shown, the lights near the eye are dimmed, so that a
hit on the player's own hull doesn't wash out the cockpit
(`point_lights.cockpit_explosion_light_scale` and
`point_lights.cockpit_explosion_distance_m` in `config.yaml`). The lights
of the sparks and smoke inside the cockpit aren't dimmed.

Light names are lower-case letters, digits and `_`. A light can't be named
`none`, `flipbook`, `volume` or `curve`.

The stock lights are the original game's lights of its particles:

| Light | What uses it |
|-|-|
| `craft_damage` | the stock emitters on objects, such as sparks, debris chips, fire, burning fragments, chaff and flares: the original game's light, 158,192 W |
| `cockpit_sparks` | the sparks in the cockpit after a hit through the shields: 30 W, as the original's light would wash out the cockpit |
| `cockpit_smoke` | the smoke in the cockpit after a hit through the shields: 0 W |

## Rules

`effects.yaml` also says which effect each explosion gets, by its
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

Each key is a cause ([Effect causes](reference/effect_causes.md)),
`dying` ([A craft's death](#a-crafts-death)) or `chaff` ([Chaff](#chaff)).
A rule is an effect's name, or a map with these keys:

| Key | Meaning |
|-|-|
| `default` | the effect for this cause |
| `genus` | effects by the genus of what blew up or was hit |
| `type` | effects by its object type |
| `weapon` | effects by the weapon of a hit or a detonation |
| `shielded` | for a hit on a target that still had shields: an effect's name, or a map with `default`, `genus`, `type` and `weapon` |
| `draw_dropped` | `false` to not draw the explosions that the game dropped because there were too many ([Dropped explosions](#dropped-explosions)). Default `true` |

A rule tries `weapon` first, then `type`, then `genus`, then `default`.
For a hit on shields, it tries the `shielded` part first. `none` draws
nothing for the explosion, but the explosion still happens in the game.

The names of genera, object types and weapons are those of the mod files
([Object types](reference/object_types.md), [Weapons](reference/weapons.md)).
When a mod renames an object type, its rules use the new name.

When a mod's rule gives an explosion no effect, the stock rule for the
cause is used. So a rule can name only the explosions it changes:

```yaml
rules:
  craft_destroyed:
    type: {tie_fighter: tie_blast}   # the other craft keep the stock effects
```

To draw nothing for an explosion, the rule must say `none`: the stock rule
isn't used then.

### Dropped explosions

The game keeps at most 32 explosions at once in a region
(`object_limits.explosions_per_region`, [Flight](flight.md)). When there
are already that many, it drops new ones: they don't happen, and do no
damage. A dying capital ship, for example, tries to make far more hull
explosions than that.

The effects can still draw the dropped explosions, where they would have
been. They play as if they had already ended: their layers play once to
their end, looping layers don't show, and `lifetime_ms` does nothing.
`draw_dropped: false` turns this off for a cause. Only some explosions can
be dropped: hull explosions, destroyed components, and hits on craft, mines,
asteroids and parts of the Death Star ([Effect causes](reference/effect_causes.md)).

The stock rules say `draw_dropped: false`, as the original game draws
nothing for these explosions. The rules of the hits on craft
(`laser_spark`, `mag_pulse_spark`, `warhead_hit`) are the exception: the
original game still makes a hit's particles when it drops the hit's spark,
or makes no spark because of the hit effects option. So the game records
a hit on a hull without shields even when it has no explosion object, and
the stock effects of these hits draw their spark only with
`when: {object: true}`, and their particles always. A mod's rule draws the
dropped explosions, unless it says `draw_dropped: false` too.

### A model's own effects

A model's settings file, `flight/models/<model>.yaml`
([Craft](craft.md#model-settings-files)), can have its own rules in an
`effects` group. They apply to the explosions whose source has this model:
the craft that blew up, the ship whose hull explodes, the craft that was
hit.

```yaml
effects:
  craft_destroyed: tie_blast
  laser_spark:
    default: green_spark              # this model's own sparks...
    weapon: {ion_cannon: ion_spark}   # ...but ion hits keep the ion look
  warhead_hit:
    shielded: shield_flash            # only hits on shields; the others use the rules
  dying: fighter_death
  scale: 1.5
```

Each key is a cause, `dying` or `chaff`. Its value is an effect's name or `none`,
or for a cause a map with `default`, `weapon` and `shielded`, as in a rule
of the effect file. `dying` and `chaff` take an effect's name or `none`.

The model's rule for a cause comes first. When it gives an explosion no
effect, the mod's rule for the cause is used, then the stock rule. So a
model only needs to name the explosions it changes. `none` draws nothing,
and the rules aren't used then. `draw_dropped` comes from the mod's or the
stock rule.

`scale` makes every explosion of the model bigger or smaller, whichever
rule gives its effect: it multiplies the sizes, offsets and spreads of the
effect's layers. A `speed` that follows the size then plays more slowly,
so a bigger explosion can last longer in the game.

### Chaff

The `chaff` rule gives a craft an effect while it drops chaff, from the
first moment it drops it to the last, or until it stops flying normally.
It takes `default`, `genus` and `type`, as `dying` does. The effect's
`whole_life` emitters emit for that time; its `lifetime_ms` ends it
sooner. The stock `chaff` effect draws the original's cyan streaks behind
the craft.

## A craft's death

A destroyed craft usually dies for a few seconds before it blows up. A
capital ship tumbles for 5 to 11 seconds while its hull explodes, and a
fighter spins out for up to 4 seconds. The `dying` rule gives the craft an
effect for that time:

```yaml
rules:
  dying:
    genus: {starship: capital_death, platform: capital_death, fighter: fighter_death}
  hull_explosion: none                   # hides the game's own hull explosions

effects:
  capital_death:
    while_dying:
      - effect: hull_burst
        rate_per_s: {start: 2, end: 20}  # from the killing hit to the end
        spread: {shape: hull}
        motion: source
      - effect: smoke_column             # a looping effect
        count: [2, 4]
        spread: {shape: hull}
        motion: source
  fighter_death:
    layers:
      - flipbook: 2008
        size: {of: source, scale: 1.5}
        frames_per_s: 15
        loop: true
```

The `dying` rule takes `default`, `genus` and `type`: the craft's genus and
object type. A model can have its own, as `dying` in its `effects` group
([A model's own effects](#a-models-own-effects)). The stock rule gives every
dying craft `wreck_flames`, the original's flames ([Stock
effects](#stock-effects)). A mod's entry replaces them for the craft it
matches, and `none` removes them: `dying: {genus: {fighter: none}}`.

The effect's layers are drawn on the craft from the killing hit, and follow
it. Its `while_dying` entries start other effects on the craft:

| Key | Meaning | Random |
|-|-|-|
| `effect` | the effect to start | |
| `rate_per_s` | how many to start per second: a number, or `{start, end}`, from the killing hit to the end of the craft's time | no |
| `count` | how many to start at once, at `delay_ms` | yes |
| `delay_ms` | when the entry starts, after the killing hit | yes |
| `spread`, `offset`, `motion` | where each effect starts and how it moves, as for a layer, with the craft as the source. `motion: source` keeps it on the hull | yes |

An entry needs `rate_per_s` or `count`. An effect that an entry starts
plays as an explosion's effect does. It ends after its `lifetime_ms`, or
when its layers end. When the craft blows up, its looping layers stop and
the others play to their end. It doesn't start its own `while_dying`
entries. An effect can have only `while_dying`, without layers.

The HD renderer starts these effects, not the game. They don't count
toward the game's limit of explosions, do no damage, and change nothing in
the game. Their times and places come from which craft it is and the moment
it started dying, so a film shows them the same way each time. The game's
own hull explosions still happen, and do their splash damage.
`hull_explosion: none` hides them, and an effect for them with
`motion: source` keeps them on the hull.

Some craft blow up at once, without dying: a craft that isn't moving, one
hit by a large warhead or object, and sometimes a craft flown by a player.
They get no dying effect. When a flight group arrives, the game can remove
a dying craft that no one owns, with no final explosion. Its effects then
end as if it had blown up.

The HD renderer follows up to 64 dying craft at once, and up to the first
16 `while_dying` entries of an effect.

## How long an explosion lasts

The game keeps an explosion that has an effect for as long as its effect
says:

- the effect's `lifetime_ms`, which can be a range, or `flipbook`. With
  `flipbook`, the explosion lasts until the six-way and flat flipbooks
  that its variant shows end, at their speed. Image groups, volumes,
  particles, flashes and looping layers don't count. When the variant shows
  no flipbook, the explosion keeps the original game's time: until the last
  image of its image group;
- without it, until its last layer ends. A layer ends after its delay and
  its `duration_ms`, or once its flipbook, volume or images have played at
  its speed, from `start_ms`. A `particles` layer ends when its last
  particle can die: after its delay, its `emit_ms` and its particles'
  longest `lifetime_ms`, and its trail's. Looping layers and emitters that
  emit for their explosion's whole life don't count, so an effect made only
  of them needs `lifetime_ms`. The log warns about it. For a layer of
  variants, the explosion's own variant counts.

The game ends the explosion on its first 4 ms step after that time. Until
then, the classic renderer shows the last image of its image group.

An explosion whose rule says `none` ends after the last image of its image
group, as in the original game. So does an explosion whose effect gives no
time, such as one whose flipbooks are missing.

A layer that plays longer than its explosion lingers ([Lingering](#lingering)).
So a long, smoky effect can have a short `lifetime_ms`: its smoke plays on,
and the game can make new explosions again sooner, so that fewer of a dying
ship's hull explosions are dropped ([Dropped explosions](#dropped-explosions)).

The game uses this time in its simulation: it decides how many explosions
there are at once, and so which later explosions happen and do their
splash damage. A homing warhead fired at a craft that blew up flies around its
explosion until the explosion ends, then detonates. A film or a
multiplayer game plays correctly only with the same mod.

## Size

When the game creates an explosion, it gives it a size, called its extent.
The classic renderer draws the sprites at that size. The effects don't use
it ([Lengths](#lengths)); the stock effects write the same sizes as
lengths. The extent depends on what the explosion is:

| Explosion | Extent |
|-|-|
| A fighter blows up | the length of its model |
| A utility craft, buoy, pilot or emplacement blows up | a quarter of the length of its model |
| A transport, freighter, container, starship or station blows up | an eighth of the length of its model |
| Rubble blows up | half the length of its model |
| A part that broke off a craft blows up | 0: the classic renderer draws no sprite |
| A capital ship breaks up (group 2006) | the length of its model, shared between the 1 to 4 explosions along it |
| A component of a craft is destroyed | the length of the component |
| A damaged hull explodes in places | a sixteenth of the length of the craft |
| A warhead hits a craft | a fixed size, half of it when the target still has shields |
| A laser hits a hull without shields (group 3000) | a fixed size, about two thirds of a warhead's |
| The Death Star's reactor explodes | 36 explosions that grow from 0 to about 7000, and two of group 2006 much larger |

The length of a model is the longest side of its bounding box.

The `explosions` section of `flight/flight.yaml` can make the explosions
of destroyed craft stop moving. See [Flight](flight.md#explosions).

## Making a six-way flipbook

A six-way flipbook is made in two steps: you export the explosion from
EmberGen with fixed settings, then `effect_bake sixway-flipbook` turns the
export into a flipbook. The bake measures everything it needs from the
export, so there's nothing to tune for each explosion. It takes a minute or
two.

The flipbook shows the explosion from one side, as EmberGen's front
camera sees it. The game lights it from any side, and shows it as
EmberGen's viewport showed it.

### The export

Use EmberGen 1.2.13 or 1.2.14. Newer versions have no orthographic camera
and no Albedo pass.

**The simulation:**

- A cubic domain, centred on the origin, that holds the explosion at every
  frame. Ground material: None.
- Raymarch sharpening as you like it. It's part of the look, and the bake
  measures it.
- The flipbook always shows the same side of the explosion, and the game
  turns each copy to a random angle on screen. Smoke that rises shows which
  way is up, so simulate without buoyancy, or give the effect's layer
  `roll: 0`.

**The light:**

- One Directional light at position (1000, 0, 0), pointing at (0, 0, 0).
  Intensity 100, white, with Inherit sun color off.
- The Ambient node off.

**The cameras:** three orthographic cameras, level, with the same width.
The width must hold the explosion at every frame, but it doesn't have to be
exact: the bake measures it.

| Camera | Yaw | What it shows |
|-|-|-|
| `cam_front` | 0 | the flipbook's view, lit from the side |
| `cam_right` | 90 | the explosion lit from the front |
| `cam_left` | -90 | the explosion lit from behind |

**The Render nodes:** HDR EXR Multi Layer, 1024 × 1024 pixels,
premultiplied alpha, Shapes Rendering: Ignore, particles off, every frame.
Six Point in world space, with the black background on. Leave the other
settings at their defaults.

| Render node | Camera | Passes | Folder |
|-|-|-|-|
| 1 | `cam_front` | Render All in both HDR and SDR, Emissive + Scattering, Albedo, Six Point 1, Six Point 2 | `cam_front` |
| 2 | `cam_right` | Render All, Emissive + Scattering, Albedo, Six Point 1 | `cam_right` |
| 3 | `cam_left` | Render All, Emissive + Scattering, Albedo, Six Point 1 | `cam_left` |

The SDR layer of `cam_front`'s pictures records how EmberGen's viewport
shows the explosion. The bake uses it to make the game show the explosion
the same way. Use the same viewport settings for all your explosions, so
that they look alike in the game.

**The VDB node:** Density and Velocity, Z Up Right Handed, in metres, every
frame, into the folder `vdb`.

**Export:** select the three Render nodes and the VDB node, and use
"Export selected". Each export runs the simulation again, and two runs
don't give exactly the same smoke, so all the files must come from one
export.

Then add a file `export.json` next to the folders:

```json
{ "playback_fps": 60 }
```

`playback_fps` is the frame rate the explosion is made to play at. At 60,
an export of 100 frames lasts 1.67 seconds in the game at `speed: 1`. If
the light's intensity isn't 100, add `"light_intensity"` with its value.

The export then looks like this, with the same file names in every folder:

```text
my_blast/
  export.json
  cam_front/      my_blast_0.exr, my_blast_1.exr, ...
  cam_right/
  cam_left/
  vdb/            my_blast_0.vdb, my_blast_1.vdb, ...
```

### The bake

```sh
effect_bake sixway-flipbook my_blast <mod>/flight/effects/flipbooks my_blast
```

The arguments are the export's folder, the folder to write the flipbook
to, and the flipbook's name. The bake writes `my_blast.yaml` and the files
it names: five `.ktx2` maps and `my_blast_cells.bin`. An effect then uses
it with `flipbook: my_blast`. A bake of 100 frames
takes a little over a minute on a 14-core Mac.

| Option | Meaning |
|-|-|
| `--pixels N` | The width of each frame, in pixels: a multiple of 32, 512 by default. Use 128 or 256 for effects that stay small on screen, such as smoke puffs. |
| `--max-error E` | Keeps fewer frames: only those the game can't rebuild from their neighbours within `E`, 0.03 by default. `0` keeps every frame. The bake prints how many frames each value from 0.01 to 0.12 keeps. For example, 0.03 kept 47 of 100 frames. |
| `--playback-fps N` | The frame rate, instead of `export.json`'s `playback_fps`. |
| `--frames FIRST-LAST` | Bakes only these frames, for example to leave out a slow end. |

### What the bake reports

| Line | What it tells you |
|-|-|
| `LOOK` | The SDR layer the look was made from, and how close the game's display gets to EmberGen's viewport: the mean error, from 0 to 1, with the look and without it. Around 0.01 is a close match. |
| `CALIBRATION` | The width of the cameras' pictures and the sharpening that the bake measured. |
| `FRAME` | For each frame, how far the flipbook's light is from EmberGen's, lit from the side, from the front and from behind. Most frames are under 15%, and some reach 25%. The first frames, which have little smoke, can be further off. "not solved" means the frame has too little smoke to measure: it uses the light of a nearby frame that has enough. |
| `WARNING` | Smoke touches the edge of a camera's picture, so it's cut off there. Make the cameras wider and export again. |
| `FRAMES` | How many frames each `--max-error` would keep. |
| `PAGES` | How much memory the flipbook takes on the GPU. |

The bake stops with an error when the export doesn't fit the recipe. The
usual causes:

- "the VDB's opacity matches the front camera's alpha poorly", or "the
  frames disagree on the cameras' width": a camera isn't level or doesn't
  have the right yaw, or the files come from different exports.
- "the pictures must be 1024 x 1024 pixels".
- "the grid isn't a cube": make the domain cubic.
- "no SDR layer": export `cam_front`'s Render All in SDR too. The message
  lists the layers it found.
- "no playback_fps": add `export.json`, or use `--playback-fps`.

### Brightness

The smoke's brightness comes from the simulation: under the same light,
smoke with a lighter colour in EmberGen is brighter in the game too. To
make one explosion's smoke darker or brighter without baking it again, set
`smoke_lighting` on its layers. It multiplies the light the smoke gets:
`smoke_lighting: 0.3` gives it 30% of the light. The fire doesn't change.

## Making a flat flipbook

A flat flipbook is a series of pictures, each with its own time. The scene
doesn't light it: it shows its pictures as they are.
`effect_bake flipbook` makes one from PNG pictures or from an EmberGen
export. It measures how the pictures move from one to the next, and the
game moves them along that motion as it blends them. So a flat flipbook
plays smoothly at any speed, and the bake can leave out the pictures that
the game rebuilds well from their neighbours.

The bake writes `NAME.yaml`, the pictures in `NAME_colour.ktx2`, and the
motion between them in `NAME_flow.ktx2`. A flipbook of a single picture has
no motion, so it has no `NAME_flow.ktx2`.

A layer uses it with `flipbook: NAME`, and a particle look with
`{flipbook: NAME}`. It plays at its own times, as a six-way flipbook does:
a layer takes `speed`, `start_ms` and `loop` ([Time](#time)), and a
particle look takes `play: {speed: S}` and `loop`. Its `size` is the
largest side of the box around its visible pixels, which the bake
measures, so empty margins don't change how big it draws
([Layer kinds](#layer-kinds)).

### From PNG pictures

```sh
effect_bake flipbook --fps 30 my_puff <mod>/flight/effects/flipbooks my_puff
```

The arguments are the folder of PNG files, the folder to write the
flipbook to, and the flipbook's name. `--fps` is the frame rate the
pictures are made to play at: at 30, 60 pictures last 2 seconds at
`speed: 1`. A bake of 60 pictures of 512 × 512 pixels takes about 2
seconds.

- The pictures play in the order of their names, with numbers sorted by
  value: `puff_2.png` comes before `puff_10.png`.
- They must all have the same size, which doesn't have to be square.
- They're 8-bit sRGB with straight alpha, not premultiplied, as paint
  programs save them.
- A single picture makes a flipbook that lasts one frame: a second with
  `--fps 1`.

### From an EmberGen export

```sh
effect_bake flipbook my_blast <mod>/flight/effects/flipbooks my_blast
```

Export the explosion as for a six-way flipbook ([The export](#the-export)),
but the bake only reads `cam_front`'s Render All, in HDR and SDR, and
`export.json`. It doesn't need the other cameras or the VDBs. The light
is baked into the pictures, and the recipe lights `cam_front` from the
side, so light the explosion as it should look in the game. As for a
six-way flipbook, the game shows it as EmberGen's viewport showed it, and
the fire keeps its full brightness, so it glows. A bake of 100 frames
takes about 6 seconds.

### Options

| Option | Meaning |
|-|-|
| `--fps N` | The frame rate the pictures are made to play at. Needed for PNG files. For an EmberGen export, it replaces `export.json`'s `playback_fps`. |
| `--pixels W` | The pictures' width in pixels. The height follows, so the pictures keep their shape. By default, PNG files keep their size, and an EmberGen export's pictures are 512 pixels wide. |
| `--max-error E` | Keeps fewer pictures, as for a six-way flipbook ([The bake](#the-bake)): 0.03 by default, and `0` keeps every picture. |
| `--frames FIRST-LAST` | Bakes only these pictures: the PNG files at these places in the order, counted from 0, or these EmberGen frames. |

The bake prints how many pictures each `--max-error` would keep
(`FRAMES`), the largest motion between two pictures it kept (`FLOW`), and
the largest side of the box around the visible pixels, in pixels (`BOX`).
The flipbook can store a motion of up to a quarter of the picture's width.
When `FLOW` says some motion went past that and was clamped, use a smaller
`--max-error`, so that the pictures it keeps are closer together.

## A volume's flipbook

A volume layer without a `fallback` draws the volume's own flipbook
instead of the volume:

- when the player turns volume explosions off (`effects.volume_explosions`
  in the settings, or Effects > Explosions > Volumes in the debug overlay);
- past the 64 volumes that the game draws at once;
- on the map and in the targeting computer.

The flipbook is a flat flipbook. It shows the volume from one side, with
the light of a sun from the upper left baked in. It plays in step with its
volume, and its smoke is as big and as bright as the volume's. When the
player makes the volumes brighter or darker with
`effects.lit_explosion_authored_ev100`, the flipbook follows.

`effect_bake volume-flipbook` makes a volume's flipbook, next to the
volume:

```sh
effect_bake volume-flipbook <mod>/flight/effects/volumes explosion001
```

The two arguments are the folder and the name of the volume. The command
draws the volume with the game's renderer, and takes a few seconds. It
writes `explosion001_flipbook.yaml`, `explosion001_flipbook_colour.ktx2`
and `explosion001_flipbook_flow.ktx2` in the volume's folder.

| Option | Meaning |
|-|-|
| `--pixels N` | The width of each picture, in pixels. 512 by default. |
| `--sun X,Y,Z` | The direction of the sun: x to the right, y up, z away from the viewer. By default, from the upper left, in front. |
| `--ambient A` | The brightness of the light from all around. 0 by default. |

## Testing

The log lists the mistakes in `effects.yaml`, with their lines,
and how many effects, rules, flipbooks and volumes the game loaded. It
counts the six-way flipbooks apart from the flat flipbooks and image
groups, so you can check that each flipbook was baked as the kind you
meant.

In the debug overlay, the Explosions window (Effects > Explosions) lists the
explosions of the camera's region with their cause, their effect and
variant, how long the effect makes them last, and the part of the rule
that picked the effect. It also counts the effects drawn, those lingering,
the sprites of the frame, and the copies left out because a limit was
reached. For the particles, it counts those that may be alive, the births
of the frame and the emitters that made them, the particles that carry a
trail, and the births and trails left out because a limit was reached.

Turn volume explosions on in the settings (`effects.volume_explosions:
true`), or in the debug overlay under Effects > Explosions.

After you edit `effects.yaml` by hand, or bake a flipbook or a volume
again, press Reload in the Explosions window to see the new version.
Changes to a model's settings file need a new mission.

### The effect editor

The effect editor makes and changes the effects, emitters, lights and
rules of `effects.yaml` in the game, and plays the effect you work on in
front of the camera.

To open it, fly a mission, show the debug overlay (the key left of 1 by
default), and pick Effects > Effect Editor. The game pauses, and the HUD
and the cockpit hide. The editor can't open on the map, in hyperspace or
in multiplayer. It shows on the computer's screen only, not in a VR
headset.

- The library on the left lists the stock entries and the mod's. Stock
  entries are read-only: Edit in mod copies one into the mod, where it
  replaces the stock one.
- A Flipbook layer shows a six-way flipbook, a flat flipbook or an image
  group, and the editor says which: "flipbook · six-way", "flipbook · flat"
  or "flipbook · image group". When you switch it to another kind, the
  editor removes the keys that the new kind doesn't take.
- The preview plays the effect's variant whose tab is open. In a layer of
  variants, it plays the variant you select, or the one that holds what
  you select. Otherwise it picks one from the preview's seed, as the game
  does for each explosion.
- Save writes the changes into the mod's `flight/effects/effects.yaml`.
  Without a mod, the changes last until the game quits.
- Revert discards the changes that aren't saved.
