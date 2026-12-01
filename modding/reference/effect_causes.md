# Effect causes

The causes that the rules in `flight/effects/effects.yaml` use
([Effects](../effects.md#rules)). For each cause, the table gives the
source, which the `of: source` lengths and the `genus` and `type` rules
use. It also says whether the explosion has a weapon for the `weapon`
rules, and whether it has a surface normal for the `normal` axis. Without
a normal, `normal` is the effect's `up`.

| Cause | When | Source | Weapon | Normal |
|-|-|-|-|-|
| `craft_destroyed` | A craft blows up: a fighter, a transport, a starship, a station, a utility craft, a buoy, a pilot or an emplacement | the craft | | |
| `hull_explosion` | A dying capital ship, or another ship without a fuselage, explodes at a point of its hull, many times while it dies; the last one is at the centre of its hull | the ship | | yes, from the hull |
| `dying_fragment` | A dying fighter, or a ship with a fuselage, throws off small burning fragments | the craft | | |
| `part_fragment` | A part that broke off a craft throws off small burning fragments | the part | | |
| `breakup_cloud` | A dying capital ship's explosions along its length, a few seconds before it blows up (group 2006) | the ship | | |
| `component_destroyed` | A component of a craft is destroyed, such as a turret or a generator | the craft; its length is the component's | the shot that destroyed it | yes, with hardware 3D, when the shot hit a face |
| `part_destroyed` | A part that broke off a craft blows up when its time runs out | the part | | |
| `rubble_destroyed` | Rubble blows up | the rubble | | |
| `warhead_hit` | A warhead hits a craft | the craft | the warhead | yes, when it hit a face of the model |
| `warhead_detonated` | A warhead detonates on its own: its time ran out, or it lost its target | the warhead | the warhead | |
| `shot_destroyed` | Another shot that isn't a laser runs out | the shot | the shot | |
| `shot_hit_shot` | A shot hits another shot, such as a warhead shot down | the shot | the shot | |
| `laser_spark` | A laser hits a hull without shields | the craft | the laser | yes, when it hit a face of the model |
| `mag_pulse_spark` | A mag pulse hits a craft, with the hit effects option off | the craft | the mag pulse | yes, when it hit a face of the model |
| `static_hit` | A shot hits a mine, an asteroid or a Death Star segment without destroying it | the object | the shot | |
| `static_destroyed` | A shot destroys a mine or an asteroid | the object | the shot | |
| `emplacement_collision` | An emplacement hits a craft | the emplacement | | |
| `chaff` | A craft drops chaff, when the game doesn't draw it as particles. No rule draws these: the `chaff` rule is for a craft while it drops chaff ([Chaff](../effects.md#chaff)) | the craft | | |
| `death_star_node` | A Death Star power node or power source is destroyed | the node | the shot | |
| `death_star_reactor_hit` | A shot hits the Death Star's reactor | the reactor | the shot | |
| `death_star_reactor_blast` | The Death Star's reactor blows up: 36 explosions over about 10 seconds | the reactor | | |
| `death_star_shockwave` | The 5 rings of the reactor's shockwave | the reactor | | |

These causes have no explosion. Their effect lasts while its source is there,
or until its `lifetime_ms`. They need no slot and change nothing in the game:

| Cause | When | Source | Weapon | Normal |
|-|-|-|-|-|
| `launched` | A flare or a warhead is launched, whatever the game's Missile Trails option, which only hides ribbon layers | the flare or the warhead; a warhead's effect starts at its centre | the flare or the warhead | |
| `part_detached` | A part breaks off a craft. The effect starts at a vertex of the part's mesh, and `spread: {shape: hull}` uses that mesh. The `genus` and `type` rules match the craft that lost it | the part; its length is the mesh's | | |
| `scrape` | A craft scrapes a surface fast enough | what it scrapes, at the point | | yes |
| `cockpit_hit` | A hit gets through the player's shields, seen from the cockpit. The effect starts at one of the cockpit's spark hardpoints, in the cockpit's space, and only the cockpit view shows it | the player's craft | | up |

The effect's `forward`, `up` and `right` axes come from the source's
orientation: a destroyed craft's explosion keeps the craft's heading and
pitch, and a hit takes the target's. The source's length is the longest
side of its model, or of its component.

A hit on a fighter is nearly always on its model's box rather than on a
face, so it has no normal (`when: {surface: false}`). Its point is then on
the box, off the hull: the layers that stay on the source
(`motion: source`) start at a vertex of the mesh nearest it instead, as
the original game's particles do.

`hull_explosion`, `component_destroyed`, and the hits on craft
(`warhead_hit`, `laser_spark`, `mag_pulse_spark`) and on objects
(`static_hit`, `static_destroyed`, `death_star_node`) can be dropped, when
the region already has as many explosions as the game allows. The effects
can draw them anyway ([Dropped explosions](../effects.md#dropped-explosions)).
The game always drops the explosion of a hit in a region other than the
player's.

`dying` isn't a cause, but the rules can also give a craft an effect
while it dies: see [A craft's death](../effects.md#a-crafts-death).
