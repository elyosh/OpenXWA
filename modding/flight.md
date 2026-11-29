# Flight settings

Three files in the mod's `flight/` folder change how the game plays in
flight:

| File | What it changes |
|-|-|
| `flight/flight.yaml` | game rules, weapons, shields, docking, lights, object counts, the camera, extra backdrop planets and the procedural suns |
| `flight/hud.yaml` | the hull and map icons of each object type, the place of the ammo icons, the target display, the target boxes, the radar blips and the target readout |
| `flight/sounds.yaml` | the sounds of each object type: engines, weapons, explosions, hyperspace, hangar and a few interface sounds |

The game reads the three files once, when it starts. Restart OpenXWA after
you change one of them.

Each file is optional. Without it, the game behaves as the original game.
Inside a file, every section and every key is optional, and a missing key
keeps the original game's behaviour. When the game finds a problem in a
value, it writes a warning or an error in the log. Usually it ignores only
that value. The sections below say when it ignores more. See
[Testing a mod](mod_folder.md#testing-a-mod).

Object types, weapon types and other game values are written as names. The
[reference pages](README.md#reference) list them. If an object type file
of your mod gives an object type a new name, use the new name here too.

## flight.yaml

`flight/flight.yaml` holds the settings for the whole game. It has these
sections:

| Section | What it changes |
|-|-|
| `rules` | rules that fix or change the original game's behaviour |
| `mission_settings` | the default mission settings of every mission |
| `weapons` | weapon colours, rates, stats, damage and linking |
| `shield_recharge` | how fast shields come back |
| `docking` | how craft dock and carry each other |
| `ai_attack` | how close AI craft get before they break off, and from how far they fire lasers |
| `mag_pulse` | what a mag pulse hit does to a craft |
| `explosions` | how explosions move |
| `warhead_lock` | the AI's warhead lock ranges, by the genus of its craft |
| `hyperspace` | how fast AI craft arrive and leave by hyperspace |
| `headlights` | a light on the nose of the player's craft |
| `object_limits` | how many craft, shots, explosions and radar blips a mission can have |
| `formations` | where the craft of a flight group fly in each formation |
| `projectiles` | the original game's values of each weapon type: damage, speed, life, side, homing |
| `homing_profiles` | how fast homing warheads turn and change speed |
| `hangar_crafts` | the craft that the player can switch to in the hangar |
| `camera` | the lag and tilt of the exterior camera, the cockpit sway and the HUD in the exterior view |
| `camera_shake` | the camera's shake and jolt in the player's hyperspace jumps |
| `cockpit_lights` | the lights that blink in the cockpit |
| `vr_hands` | the models of the player's hands in VR |
| `particle_lights` | the lights of sparks, smoke and other effects on craft |
| `backdrops` | extra planet backdrops for missions |
| `suns` | the procedural suns and their lens flare |
| `speed_effect` | streaks of dust that show the player's speed |

Check the spelling of section and key names. The game ignores a section
that it doesn't know, and several sections, such as `rules`, `weapons`,
`docking` and `shield_recharge`, ignore unknown keys without a warning.

Some of these settings can also be set for one mission or for one model:

- A mission file can have its own `settings`, `object_limits` and
  `headlights`, and can pick weapon profiles for its flight groups. See
  [Missions](missions.md).
- A model settings file, `flight/models/<model>.yaml`, can set weapon
  colours, rates, stats and hardpoint kinds, shield rates, a docking
  height, AI attack ranges, mag pulse hits, warhead lock ranges and HUD
  settings for the craft that use the model. A model can also have a
  gravity well, and its own hyperspace speeds. See [Craft](craft.md).

This page describes the game-wide form of each setting.

### rules

Each rule changes one behaviour of the original game. Most rules fix a
problem or lift a limit. Turn on only the rules that your mod needs.

```yaml
rules:
  hangar_red_alert_any_mothership: true
  no_fire_from_destroyed_hardpoints: true
  starship_ambient_sounds: true
  weapon_iff_swap: none
```

All rules are `true` or `false` and are off by default, except
`weapon_iff_swap`, which takes a name, and `player_weapon_jamming`, which
is on by default.

| Key | Meaning |
|-|-|
| `reset_combat_music_at_mission_load` | Each mission starts with a fresh combat music state, instead of the state that the previous mission left. |
| `hangar_red_alert_any_mothership` | A departure mothership of any type can set off the hangar's red alert. In the original game, only three types of mothership can. |
| `classic_hide_destroyed_engine_glows` | Classic graphics stop drawing the engine glows and lights of a destroyed or hidden part, as modern graphics already do. This rule only changes drawing. |
| `weapon_iff_swap` | Which shots use the weapon of the firing craft's side, for example Imperial lasers instead of Rebel lasers for an Imperial craft. `turrets` (the default, as in the original game) swaps only shots from turrets. `none` swaps no shots. `all` swaps all shots. A model's `weapons.switch_by_iff` setting replaces this rule for that model. |
| `ai_attack_uses_max_speed_cache` | When an AI craft is attacked, it compares its top speed with the attacker's using the speeds that the craft's stats profiles set. The original game uses the speeds of the craft records. |
| `fire_needs_decharge_rate` | A craft fires `rebel_laser`, `imperial_laser` or `ion_cannon` only when the cannon's charge is at least the craft's decharge rate. In the original game, any charge above 0 is enough. |
| `no_starship_fire_from_destroyed_racks` | A freighter, starship, platform or satellite doesn't fire lasers or warheads from a weapon whose part is destroyed. |
| `starship_ambient_sounds` | Craft play their `starship_ambient` sound when the player's craft is near. See [sounds.yaml](#soundsyaml). |
| `no_player_warhead_slot_cap` | Each warhead launcher of a player's craft can hold more than 9 warheads, at the start and when the craft reloads in the hangar. The original game only allows this for the Missile Boat. |
| `gunner_weapon_select_in_seat` | In a gunner seat, the weapon key works, and changing seats keeps the selected weapon. In the original game, the key does nothing in a seat, and changing seats selects the lasers again. |
| `gunner_fires_selected_group` | A gunner seat fires the first turret laser group, or the first ion group when the player selected ions, if the gunner cockpit has a hardpoint for it. The original game fires all turret laser groups. |
| `gunner_warheads_need_cockpit_hardpoint` | A gunner seat fires warheads only when the gunner cockpit has a warhead hardpoint. The original game always allows it. |
| `no_fire_from_destroyed_hardpoints` | A craft doesn't fire lasers or warheads from a hardpoint on a destroyed part. |
| `tie_fighter_energy_step_always_high` | The TIE Fighter always gets its larger speed change for each step of energy moved to or from its engines. In the original game, it gets it only with spare engine power. |
| `player_turret_racks_keep_charge` | A player's shot doesn't drain the craft's turrets. In the original game, a starfighter's shot drains every weapon that fires. |
| `rearm_follows_both_statuses` | When a supply craft rearms a craft, it reads both warhead statuses of the craft's flight group. The original game only reads the first one. |
| `warhead_collision_bonus_any_target` | When a craft hits another craft, its warheads always add to the damage. In the original game, they add to it only when the target is a starship or a platform. |
| `turbolaser_hardpoint_types` | Hardpoint types `custom_1` to `custom_6` fire new weapon types. See [Hardpoint kinds](#hardpoint-kinds). |
| `gun_turret_hardpoints` | Each turret position of a starship belongs to the gun turret part that holds it, or to the nearest one. A gun turret part doesn't fire at targets behind it, and its hardpoints aren't copied to the other side of the model. Gun turret parts are parts of type `gun_turret`, `rotary_gun_turret`, `small_gun`, `weapon_system_1` or `weapon_system_2`. |
| `player_weapon_jamming` | `false` turns off the jamming of the player's weapons near enemy starships and platforms. The default is `true`. |
| `super_star_destroyer_jamming` | The Super Star Destroyer jams the player's weapons near its hangar. In the original game, it never jams. |
| `two_launcher_fixes` | Fixes for craft with two warhead launchers. The hangar menu shows the second launcher of any such craft and lists its warheads. Loading one launcher keeps both launchers counted. Each launcher gets the warhead count of the warhead it loads. A supply craft reloads the warhead that each launcher holds. The weapon key skips an empty launcher. |
| `starship_missile_defense_any_warhead` | A starship's missile defense can fire any warhead. The original game fires only missiles and advanced missiles. |
| `weapon_rack_count_from_record` | A craft's weapon count includes all laser groups and warhead launchers of its craft record. The original game counts the laser groups, plus the turrets of craft that fire from points over their hull. |
| `overlapping_fly_by_sounds` | The fly-by and engine wash sounds of several craft can play at the same time. In the original game, one of these sounds doesn't start while it is already playing. |
| `hangar_droid_parts_from_model` | Each of the two hangar droids moves the parts that its model lists in the [`hangar_droid` group](models.md#hangar-droids), and no others. In the original game, the first droid nods part 3 and the second droid swings part 1 and spins part 2, whatever model they use. |
| `no_pilot_ejections` | No pilot ejects from a starfighter. In the original game, about one starfighter in eight can eject a pilot, when one of its systems is hit or when it is destroyed. |
| `no_escape_pod_ejections` | No escape pod ejects from a transport, starship or platform. In the original game, each transport and platform can eject one pod, and each starship two. |
| `ejected_craft_team_9` | Escape pods and pilots are on team 9 instead of the team of the craft they come from. Their IFF doesn't change. Each mission's team table says which teams are hostile to team 9, so whether the AI attacks the pods depends on the mission. |
| `ejected_craft_skip_setup` | Escape pods don't get the AI plan that the original game gives them. Pilots keep the random speed and direction that every ejected craft starts with. In the original game, pilots then get a speed of 80 and a direction based on their craft's. |
| `skirmish_ejections` | The craft of a skirmish mission can eject pilots and escape pods. In the original game, they can't. |
| `player_waves_any_mission` | In any mission, a player who loses their craft takes the next craft of their flight group, if there is one. This gives the player lives when their flight group has several craft or waves. In the original game, this only happens in a skirmish. In other missions, the player is out of the mission. |
| `craft_jumping_any_mission` | The key that jumps to another craft (J) works in any mission. In the original game, it only works in a quick start or a skirmish. |
| `no_difficulty_rank_changes` | The difficulty doesn't change the AI ranks of the flight groups. In the original game, at a mission's start, Easy gives the flight groups friendly to the player two more ranks, up to 5, and takes one rank from the others. Hard gives the flight groups hostile to the player one more rank, up to 5. |
| `ai_arrival_stops_before_point` | An AI craft arriving from hyperspace without an arrival speed of its own slows down near its point and stops before it. It slows to a third of the distance to its point when that distance is less than 3 times its speed, and stops when the distance minus its speed is 0 or less, or no longer goes down. In the original game, it stops once it has passed its point, if it's within 65536 units, and the Super Star Destroyer has a test of its own. |
| `ai_warheads_attack_on_hit` | An AI craft's warhead marks its target as attacked when it hits, as other weapons do. In the original game, the launch marks it. That hit then isn't counted by the `attacked` trigger condition, and the target's "abort when attacked" order and the search for its attackers react at the launch. |
| `one_jamming_beam_stops_turrets` | A craft's turrets stop firing when one player's jamming beam is on it. In the original game, it takes three beams on the same craft. One or two beams only slow down the turrets' fire. |
| `no_turret_idle_spin` | A rotary gun turret without a target doesn't turn. In the original game, it turns back and forth, and changes direction at random. |
| `no_top_ai_dual_warheads` | An AI craft of the top skill tier doesn't fire both warheads of a launcher at once when its hull is damaged. In the original game, it does once its hull damage reaches its system damage threshold, unless it's disabling its target. Craft in Death Star missions still fire both. |
| `no_turret_warhead_self_defense` | Turrets don't shoot down the warheads locked on their own craft. In the original game, they do. |
| `no_turret_warhead_escort_defense` | Gun turrets don't look for the warheads locked on the craft that their order protects. In the original game, they shoot them down. |
| `no_explosion_splash_damage` | Explosions don't damage or push the objects around them. This includes the shockwave of the Death Star's reactor. |
| `no_engine_wash` | The engines of starships don't damage players that fly behind them, and the engine wash sound doesn't play. |
| `ai_shields_charge_to_full` | AI starfighters charge their shields up to 100%. In the original game, they charge them up to 200%. |
| `player_attacker_limit_by_difficulty` | At most 2, 3 or 4 AI craft attack a player at once, on Easy, Medium and Hard. In the original game, when the AI's attack order matches only that player, the limits are 4, 8 and 100. |
| `no_throttle_turn_rate` | A player's craft turns at its full rate at any throttle. In the original game, it turns fastest at 1/3 throttle, and slower above and below. |
| `no_energy_turn_rate` | The laser and shield energy settings don't change how fast a player's craft turns. In the original game, low settings make it turn faster and high settings slower. |
| `no_ai_laser_convergence` | AI craft don't converge their lasers when they attack. |
| `no_player_laser_convergence` | Craft start with their lasers not converged, and players can't converge them: the convergence key says that it isn't available. |
| `two_launcher_advanced_missiles` | A craft with two warhead launcher types, such as the Missile Boat, loads advanced missiles in its first launcher. The launcher still gets as many as it would get missiles. In the original game, it loads missiles. |

### mission_settings

Mission settings change things that the original game hard-codes for some
missions. A mission file sets them in its `settings` section, and
`mission_settings` in `flight.yaml` sets the default for every mission. Both
take the same keys. A key in a mission file replaces the same key of
`mission_settings` for that mission.

```yaml
mission_settings:
  hide_friendly_arrival_messages: true
  warhead_collision_damage: false
```

| Key | Meaning |
|-|-|
| `red_alert` | `true` puts the hangar on red alert. `false` keeps it off. |
| `hide_hyperspace_exit_messages` | `true` hides the message shown when a fighter leaves by hyperspace. |
| `hide_friendly_arrival_messages` | `true` hides the "entering area" messages of friendly flight groups. |
| `skip_arrival_messages_iff` | The IFF (0 to 254) whose arrival messages are skipped, or `all` or `none`. |
| `force_player_in_turret` | A mission time such as `"0:00:08"`, at which the player is put in the turret, or `false`. |
| `disable_player_lasers` | `true` stops the player from firing lasers. |
| `disable_player_warheads` | `true` stops the player from firing warheads. |
| `warhead_collision_damage` | `false` stops a craft's warheads from adding to the damage when it hits another craft. The default is `true`. |
| `damage_through_shields_on_hard` | `true` lets craft parts take damage while the shields are up, on hard difficulty too. The original game only does this on easy and medium. |
| `target_key` | Makes the target key (O) target craft of chosen flight groups. |
| `proximity_triggers_check_craft_only` | `true` makes proximity triggers ignore every object that isn't a craft. |
| `order_of_battle` | The flight groups, names and text of the order of battle in the briefing. |
| `use_hyperspace_speeds` | `false` keeps the original game's hyperspace arrivals and departures, even with the speeds of the `hyperspace` section. The default is `true`. |
| `hyperspace_regions` | What happens when the player jumps to a region: the look of the jump, and the sound when the player arrives. |

Without a value, the game keeps the original game's behaviour. The
original game puts the hangar on red alert in mission 20, hides the
hyperspace exit message in mission 49, skips the arrival messages of IFF 1
in missions 49 to 52, and puts the player in the turret at 0:00:08 in
mission 1. [Missions](missions.md) describes each key in full.

### weapons

The `weapons` section changes weapons for every craft. A model settings
file has the same `weapons` group, for the craft that use the model. For
each value, the game uses the model's value first, then the value of
`flight.yaml`, then the original game's value.

```yaml
weapons:
  impact: {rebel_laser: 0xff0000, imperial_laser: 0x00ff00}
  rates: {decharge: 4, recharge: 2, cooldown_ms: 188}
  ai_torpedoes: {per_pass: 6, per_target: 16}
  fire_ratio_by_rank: {novice: 4, officer: 3, veteran: 2, ace: 2, top_ace: 1, super_ace: 1}
  damage_by_difficulty: {easy: 0.5, medium: 0.25, hard: 1}
  hardpoint_kinds: {custom_1: laser}
```

| Key | Meaning |
|-|-|
| `impact` | The colour of the marks that each weapon type leaves on hulls. |
| `rates` | Laser charge rates and the time between shots. |
| `decharge_percent`, `recharge_percent` | Scale the laser charge rates of every craft. |
| `energy_transfer` | How the player moves energy between lasers and shields. |
| `ai_torpedoes` | How many warheads the AI fires at a big target. |
| `impact_spin` | Whether a warhead hit spins the craft that it hits. |
| `system_damage` | The system damage that ion weapons do. |
| `turret_ignore` | The kinds of objects that AI turrets ignore, by weapon type. See [Turret targets](craft.md#turret-targets). |
| `fire_ratio_by_rank` | How fast AI turrets and launchers fire, by rank. |
| `damage_by_difficulty` | The damage that parts take through shields, by difficulty. |
| `limit_linked_warhead_fire_rate` | Slows down linked warhead fire. |
| `linking_rules` | When the AI and the player can fire lasers and ions together. |
| `stats`, `warhead_capacity_percent`, `energy_speed_percent`, `linking` | Weapon profiles, which missions can pick for each flight group. |
| `hardpoint_kinds` | Whether each hardpoint type fires lasers, warheads or nothing. |

Weapon types are written as names, such as `rebel_laser`. See
[Weapons](reference/weapons.md) for the names.

#### Impact colours

`impact` maps weapon types to colours. A laser that hits a hull leaves a
mark of its weapon type's colour. The colour is a hex RGB number such as
`0xff0000`. Without a colour, or with `0`, the mark stays white, as in the
original game.

A model's `weapons.colors.impact` and `weapons.by_markings` settings take
priority for the shots of its craft. The model settings also set the bolt
variants and the colours of the charge bars. See [Craft](craft.md).

#### Laser rates

```yaml
weapons:
  rates: {decharge: 4, recharge: 2, cooldown_ms: 188}
  recharge_percent: 150
```

| Key | Meaning |
|-|-|
| `rates.decharge` | The charge that one shot of the player's lasers uses. The original values are 3 for the TIE Fighter and the TIE Bomber, 4 for other starfighters and 3 for other craft. |
| `rates.recharge` | The charge that comes back to each laser each game second. The original values are 3 for the TIE Fighter and the TIE Bomber, and 2 for other craft. |
| `rates.cooldown_ms` | The time that each laser fired adds before the group's next shot, in milliseconds. The original value is 188. |
| `rates.decharge_percent` | Scales the decharge rate, in percent. The default is 100. |
| `rates.recharge_percent` | Scales the recharge rate, in percent. The default is 100. |
| `decharge_percent` | Scales the decharge rate of every craft, after `rates.decharge_percent`. The default is 100. Only in `flight.yaml`. |
| `recharge_percent` | Scales the recharge rate of every craft, after `rates.recharge_percent`. The default is 100. Only in `flight.yaml`. |

All values are 0 or more. The decharge and recharge values are whole
numbers.

The game uses these rates in place of the original ones when `flight.yaml`
has `rates`, `decharge_percent` or `recharge_percent`, when the craft's
model has `rates`, or when the craft's weapon profile sets `decharge_rate`
or `recharge_rate`. Otherwise the original rules apply. Even a value of 100
in `decharge_percent` turns the rates on.

The decharge rate only applies to the player's laser shots. The racks of
the player's turrets then keep their charge, where the original game drains
them too. AI shots still use 1 charge, as in the original game. The
cooldown applies to every craft.

A weapon profile can also set the decharge rate, the recharge rate and the
cooldown of each weapon type, with `decharge_rate`, `recharge_rate` and
`fire_rate_ms`. See [Weapon profiles](#weapon-profiles). The percents still
scale the profile's values.

#### Energy transfer

`energy_transfer` changes how the player moves energy between the lasers
and the shields.

```yaml
weapons:
  energy_transfer: {rate: 4, penalty: 0, laser_limit: 100, shield_limit: 800}
```

| Key | Meaning |
|-|-|
| `rate` | The shield energy that one unit of laser charge is worth. The original value is 32 for the Missile Boat and 4 for other craft. |
| `penalty` | When the lasers charge the shields, each unit of laser charge is worth `rate` minus `penalty`, and at least 1. The default is 0. |
| `laser_limit` | The most laser charge that one key press moves. The default is 100. |
| `shield_limit` | The most shield energy that one key press moves. The default is 800. |

#### AI warheads

`ai_torpedoes` limits the warheads that an AI craft fires at a starship, a
freighter, a platform, a container, a weapon emplacement or, in newer
missions, a transport.

```yaml
weapons:
  ai_torpedoes: {per_pass: 6, per_target: 16}
```

| Key | Meaning |
|-|-|
| `per_pass` | The most warheads fired in one attack run. The default is 6. |
| `per_target` | The most warheads homing on the target at once. The default is 16. |

#### Impact spin

`impact_spin` decides whether a warhead hit spins the craft that it hits.

```yaml
weapons:
  impact_spin: {enabled: true, speed_percent: 50, angle_percent: 50}
```

| Key | Meaning |
|-|-|
| `enabled` | `true` or `false`. Without it, the game option decides, as in the original game. |
| `speed_percent` | Scales the speed of the spin, in percent. The default is 100. |
| `angle_percent` | Scales the angle of the spin, in percent. The default is 100. |

The values come from the model of the craft that is hit.

#### System damage

`system_damage` changes the damage that ion weapons do to a craft's
systems.

```yaml
weapons:
  system_damage: {max: 1000, ion_cannon: 1, ion_cannon_turbo: 2, turbolaser_ion: 4, ion_pulse: 30}
```

| Key | Meaning |
|-|-|
| `max` | The most system damage that a craft can take. The default is 1000. This value comes from the model of the craft that is hit. |
| `ion_cannon`, `ion_cannon_turbo`, `turbolaser_ion`, `ion_pulse` | The system damage of one hit of that weapon type. The defaults are 1, 2, 4 and 30. These values come from the model of the craft that fired. |

If your mod gives one of these weapon types a new name, use the new name
as the key.

With `system_damage`, or with the laser rates on, system damage stops at
`max`. In the original game, the damage stops growing once it reaches
1000, but one hit can take it past 1000.

#### Rank and difficulty

These keys change rules of the original game. They are only read from
`flight.yaml`.

| Key | Meaning |
|-|-|
| `fire_ratio_by_rank` | A factor for each rank. The time between two shots of an AI turret or launcher is multiplied by the factor of its flight group's rank. The map needs all six ranks. In the original game, the factors are 4, 3, 1, 2, 2 and 2, from `novice` to `super_ace`. |
| `damage_by_difficulty` | A factor for each difficulty. The damage that a craft's parts take while its shields are up is multiplied by the factor of the difficulty. The map needs all three difficulties. In the original game, the damage is halved on easy and divided by 4 on medium. |
| `limit_linked_warhead_fire_rate` | `true` multiplies the time between two warhead shots by the number of warheads fired together. |

The factors can have decimals. A map that misses a rank or a difficulty is
ignored. [Weapons](reference/weapons.md#ranks) lists the rank and
difficulty names.

#### Linking rules

```yaml
weapons:
  linking_rules:
    prevent_ai_lasers_ion_when_disabling: true
    prevent_ai_ion_when_not_disabling: true
    prevent_player_linked_lasers_ion: true
```

| Key | Meaning |
|-|-|
| `prevent_ai_lasers_ion_when_disabling` | The AI doesn't fire lasers while it disables its target. |
| `prevent_ai_ion_when_not_disabling` | The AI doesn't fire ions when it isn't disabling its target. |
| `prevent_player_linked_lasers_ion` | The player can't link the lasers and the ions. |

Each rule is `true` or `false`, and off by default. A `linking` weapon
profile can set the same rules for some craft.

#### Weapon profiles

A weapon profile is a named set of values. A mission picks a profile for a
flight group, so the same craft can have different weapons in different
missions or flight groups. There are four kinds of profile, each in its own
map:

| Map | What a profile sets | Key that picks it in a mission |
|-|-|-|
| `stats` | the stats of each weapon type | `weapon_profile` |
| `warhead_capacity_percent` | how many warheads a craft loads | `warhead_profile` |
| `energy_speed_percent` | the speed change for each step of engine energy | `energy_profile` |
| `linking` | the laser link mode and the linking rules | `linking_profile` |

```yaml
weapons:
  stats:
    default:
      rebel_laser: {range_m: 1600, fire_ratio_ms: 944, precise: false, spread_mask: 63}
      imperial_laser:
        fire_rate_ms: 188
        player_easy: {fire_rate_ms: 156, power: 350}
    heavy_guns:
      turbolaser_green_light: {power: 900, range_m: 5000}
  warhead_capacity_percent:
    default: {space_bomb: 50, heavy_rocket: 50}
  energy_speed_percent:
    default: {all: 12.5, player: 12}
  linking:
    default: {laser_link: 2, prevent_player_linked_lasers_ion: true}
```

Profile names have up to 47 characters, and can be written in any case.
The profile named `default` applies to flight groups that don't pick a
profile. A flight group picks a profile in its entry of the mission file.
See [Missions](missions.md).

The game looks for the picked profile in the model settings file of the
craft, then in `flight.yaml`. A flight group that uses a profile only gets
that profile's values. A key that the profile doesn't set gets the original
game's value, not the `default` profile's value. If neither file has the
profile, the flight group gets the original game's values, and the log says
so.

##### stats

Each `stats` profile maps weapon types to stats. Stats with a unit in their
name can have decimals. The other stats are whole numbers, except
`precise`, which is `true` or `false`, and `side` and `side_model`, which
are names. The units are described in
[Craft](craft.md#units). [Weapons](reference/weapons.md#weapon-types)
gives the speed, power, life and score of each weapon type in the original
game.

| Stat | Meaning |
|-|-|
| `speed_mglt` | The speed of a shot, in MGLT. A shot of a fighter or of a player's craft also gets the speed of the craft that fires it. |
| `power` | The damage of a shot, in the points of hull and shields. The shield of the side that is hit takes the damage first, and only the rest goes on to the parts and the hull. A starship or a platform takes 1/16 of the damage, and a freighter or a container 1/4. |
| `power_speed_percent` | The percent of the firing craft's speed added to the power of its shots. The original value is 100. Turret shots get no speed bonus. |
| `duration_ms` | How long a shot lives, in milliseconds, from 0 to 262140. A shot that a mine fires lives twice as long. |
| `duration_offset_ms` | How long a turret shot lives after the time it needs to reach its target, in milliseconds. The original value is 236. |
| `score` | The score that a warhead hit gives the player and the player's team. The score goes back down when the warhead runs out of time without a hit. |
| `fire_rate_ms` | Lasers: the wait after a volley, in milliseconds, for each cannon that fired, so that linked cannons wait longer. Warheads: the wait after each warhead. The original values are 188 for lasers and 1888 for warheads. |
| `fire_ratio_ms` | The wait between two shots of a turret, in milliseconds. By default, the `cooldown_ms` of the laser group in the craft record. AI turrets wait 2 to 4 times longer, by skill, or by `fire_ratio_by_rank`. |
| `range_m` | The range of a turret, in metres. By default, the `range_m` of the laser group. |
| `precise` | `false` makes the shots of AI turrets spread. In the original game, AI turrets aim exactly. A player's turret shots always spread. |
| `spread_mask` | How far turret shots spread, in angle units where 65536 is a full turn. Use a value of the form 2ⁿ − 1, such as 255, about 1.4 degrees. The original value is 255. |
| `decharge_rate` | The charge that a player's shot takes from its cannon. It replaces `rates.decharge`. A cannon holds up to 127 charge. |
| `recharge_rate` | The charge that comes back to a cannon each game second, for each step of the laser recharge setting above the middle. Below the middle, the cannons lose charge at the same rate. It replaces `rates.recharge`. |
| `high_power_charge` | When a cannon's charge reaches this value, `rebel_laser`, `imperial_laser` and `ion_cannon` fire their turbo version. The original value is 64. |
| `side` | Which side the weapon type belongs to: `rebel`, `imperial` or `none`. When the craft swaps weapons by IFF (see `weapon_iff_swap`) and its IFF is on the other side, it fires the `side_model` weapon instead. A weapon with `none` is never swapped. |
| `side_model` | The weapon that the craft fires instead when it swaps this weapon, such as `imperial_laser` for `rebel_laser`. Set it to the weapon type itself to turn off the swap for this weapon. Without `side` and `side_model`, the original game's values apply. |

A weapon type can also have stats for the player, for one difficulty, or
for both, in the maps `player`, `easy`, `medium`, `hard`, `player_easy`,
`player_medium` and `player_hard`. For each stat, the game tries the
player and difficulty form first, then the player form, then the
difficulty form, then the plain value. For each of these, it tries the
model's profile first, then the profile in `flight.yaml`. If none sets the
stat, the original value stays.

When a laser's charge reaches `high_power_charge`, it fires the next weapon
type, its high-power type, such as `rebel_laser_turbo` after `rebel_laser`.
The laser then uses the rates of that weapon type.

##### warhead_capacity_percent

Each profile maps warhead names to the percent of a launcher's capacity
that a craft loads with that warhead. The original percents go from 25 to
100. A craft always gets at least 1 warhead. The warhead names are in
[Weapons](reference/weapons.md#warheads).

##### energy_speed_percent

Each profile sets how much speed a craft gains or loses for each step of
energy moved to or from its engines. The value is a percent of the craft's
top speed, from 0 to 100.

| Key | Meaning |
|-|-|
| `all` | The value for every craft. |
| `player` | The value for the player's craft. Without it, the player's craft uses `all`. |

The original value is 6.25 for the TIE Bomber, 18.75 for the TIE Fighter
with spare engine power, and 12.5 for other craft.

##### linking

| Key | Meaning |
|-|-|
| `laser_link` | The laser link mode of the craft: `1` fires one cannon at a time, `2` fires half of the cannons together, and `3` fires all of them together. It replaces the mode that the player picks with the link key, and the mode of AI craft. Other values make the craft fire wrongly. |
| `prevent_ai_lasers_ion_when_disabling`, `prevent_ai_ion_when_not_disabling`, `prevent_player_linked_lasers_ion` | The linking rules, as in `linking_rules`. A rule that the profile sets replaces the one of `linking_rules`. |

#### Hardpoint kinds

`hardpoint_kinds` maps hardpoint type names to the kind of weapon that
hardpoints of that type fire, `laser`, `warhead` or `none`. A model's
own `hardpoint_kinds` takes priority for its craft. A hardpoint type that
neither map lists keeps its original kind. The hardpoint type names are in
[Model values](reference/model_values.md#hardpoint-types), and the kinds in
[Weapons](reference/weapons.md#hardpoint-kinds).

In the original game, hardpoint types `custom_1` to `custom_6` fire
nothing. To use them for new turbolasers, turn on the
`turbolaser_hardpoint_types` rule and give them a kind:

```yaml
rules:
  turbolaser_hardpoint_types: true
weapons:
  hardpoint_kinds: {custom_1: laser, custom_2: laser, custom_6: laser}
```

With the rule, these hardpoint types fire these weapon types:

| Hardpoint type | Weapon type |
|-|-|
| `custom_1` | `turbolaser_red_medium` |
| `custom_2` | `turbolaser_red_heavy` |
| `custom_3` | `turbolaser_green_light` |
| `custom_4` | `turbolaser_green_medium` |
| `custom_5` | `turbolaser_green_heavy` |
| `custom_6` | `custom_weapon` |

The other hardpoint types fire the same weapon types as in the original
game.

### shield_recharge

```yaml
shield_recharge:
  starships: true
  starships_on_easy: false
  double_starfighter_shields: false
  rate_percent: 100
```

Without the section, the original rules apply. With it, the game uses
these rules, and the shield rates that the model settings files give (see
[Craft](craft.md)):

| Key | Meaning |
|-|-|
| `starships` | Starships recharge their shields. The default is `true`. |
| `starships_on_easy` | Starships and other craft that aren't starfighters also recharge on easy difficulty. The default is `false`. |
| `double_starfighter_shields` | A starfighter's shields charge up to twice their usual maximum. The default is `false`. |
| `rate_percent` | Scales every recharge rate, in percent. The default is 100. |

With the section, the recharge rate of each craft is:

- for the player's craft, its model's player rate, else its model rate,
  else 20;
- for an AI starfighter, its model rate. The AI also turns on shield
  recharge whenever the shields are below their maximum;
- for an AI starship, its model rate when `starships` is on and the
  difficulty isn't easy or `starships_on_easy` is on, else 0;
- for other AI craft, their model rate. The AI only turns on their shield
  recharge when the difficulty isn't easy or `starships_on_easy` is on.

A model without shield settings has a rate of 20 for starfighters, 5 for
each live shield generator on the Star Destroyers, the Interdictor and the
Super Star Destroyer, 5 for other starships, and 0 for other craft.

### docking

```yaml
docking:
  dock_to_small_sets_big: true
  ai_offsets_own_dock_point: true
  carried_offsets_carrier_dock_point: true
  player_approach_height: true
  player_snaps_to_target_orientation: true
```

Each key is `true` or `false`, and `false` by default, which keeps the
original rule.

| Key | Meaning |
|-|-|
| `dock_to_small_sets_big` | A model's `dock_to_small` hardpoint also sets its `dock_to_big` point. A `dock_to_big` hardpoint that comes after it still sets its own point. |
| `ai_offsets_own_dock_point` | An AI craft that boards or picks up a target lines up its own dock point with the target's. In the original game, it only uses the target's dock point. |
| `carried_offsets_carrier_dock_point` | A carried craft sits at the carrier's dock point, less its own. In the original game, only its own dock point counts. |
| `player_approach_height` | The player's craft approaches its docking target at a height that the target's model limits. |
| `player_snaps_to_target_orientation` | Once docked, the player's craft turns to match the target's heading, pitch and roll. |

With `player_approach_height`, the approach height is the smaller of the
gap between the target's `dock_from_big` point and the player's
`dock_to_big` point, and a limit from the target's model. A
model sets the limit with `docking.approach_height_m` in its settings file
(see [Craft](craft.md)). Without it, the limit is 0 for `space_colony2`
and 22.75 m for other models. The original game approaches at twice the gap,
and not at all for `space_colony2`.

### ai_attack

`ai_attack` takes the keys of the `ai_attack` group of a model settings
file, for every craft. A key of the craft's model replaces the same key
here. See [Craft](craft.md#ai_attack) for the keys.

```yaml
ai_attack:
  break_range_m: {target_offset: {shipyard: 0}}
  laser_range_m: {novice: 600, officer: 800, veteran: 1000, ace: 1000, top_ace: 1000, super_ace: 1000}
```

With `laser_range_m`, the laser range of every AI craft follows the rank of
its flight group, and not the pilot's skill. A rank that you leave out keeps
its original range.

### mag_pulse

`mag_pulse` sets what a mag pulse hit does to every craft. A model's
`mag_pulse` group replaces it. See [Craft](craft.md#mag_pulse).

```yaml
mag_pulse:
  drain_only: true
  disable_time_ms: {small: 14160, large: 28320}
```

| Key | Meaning |
|-|-|
| `drain_only` | `true` makes a hit on a player's craft only drain the lasers. In the original game, it also knocks out the cannons when they work. |
| `disable_time_ms.small` | How long a hit stops an AI fighter, transport, utility craft, pilot droid or weapon emplacement from firing. The default is 14160. |
| `disable_time_ms.large` | The same for other AI craft. The default is 28320. |

The times go from 0 to 262140 milliseconds.

### explosions

`explosions` sets how explosions move.

```yaml
explosions:
  destroyed_objects:
    stop_ms: 500
```

| Key | Meaning |
|-|-|
| `destroyed_objects.stop_ms` | How long the explosion of a destroyed craft, piece of debris or rubble takes to stop. |

When a craft, a piece of debris or rubble is destroyed, it turns into its
explosion. In the original game, the explosion keeps moving at the
object's speed until it ends. With `stop_ms`, it slows down evenly and
stops after that time. With 0, it stops at once.

The time goes from 0 to 262140 milliseconds. Without the key, explosions
move as in the original game.

Only the explosions move differently, but the game uses their position: a
homing warhead fired at a craft that blew up flies around its explosion
until the explosion ends, then detonates, and where the explosion is
decides where the warhead's splash damage happens. So a film or a
multiplayer game plays correctly only with the same `stop_ms`.

### warhead_lock

`warhead_lock` sets the AI's warhead lock ranges against big targets, by
the genus of the AI's own craft. A model's `warhead_lock` group replaces
them. See [Craft](craft.md#warhead_lock).

```yaml
warhead_lock:
  ai_lock_range_m:
    starship: {big: 4970.95, big_top_tier: 5965.14}
```

`ai_lock_range_m` maps a [genus](reference/object_types.md#genus) to
`big` and `big_top_tier`, in metres, as in a model's
`warhead_lock.ai_lock_range_m`. In this example, AI starships fire
warheads at big targets from these distances.

### hyperspace

The `hyperspace` section sets how fast AI craft arrive and leave by
hyperspace. A model's `hyperspace` group can set its own speeds. See
[Craft](craft.md#hyperspace).

```yaml
hyperspace:
  arrival_speed_mglt: 4800
  arrival_braking_seconds: 0.5
  departure_speed_mglt: 4800
  departure_acceleration_mglt: 48000
```

| Key | Meaning | Default |
|-|-|-|
| `arrival_speed_mglt` | How fast an arriving craft flies, from 0.444 to 14563 MGLT. | none: the original arrival |
| `arrival_braking_seconds` | How long an arriving craft takes to slow down to its normal speed, from 0 to 60 seconds. 0 stops it at once. | 0.5 |
| `departure_speed_mglt` | The speed at which a craft jumps away, from 0.444 to 14563 MGLT. | 1600 |
| `departure_acceleration_mglt` | How much speed a craft gains in each second while it jumps away, in MGLT. | 666.667 |

Without the section, and without a model's speeds, craft arrive and leave
as in the original game:

- An arriving craft appears 12.8 km before its arrival point, flies at
  1600 MGLT, slows down in steps over the last few seconds, and stops where
  it passes closest to its point. The arrival takes about 11 seconds.
- A craft that leaves speeds up by 666.667 MGLT each second, and jumps when
  it reaches 1600 MGLT.

With an arrival speed, the craft still appears 12.8 km before its point. It
flies at that speed, slows down over `arrival_braking_seconds`, and stops
exactly where it passes closest to its point: the point itself for a flight
group leader, and its place in the formation for a wingman. With
`departure_speed_mglt` or `departure_acceleration_mglt`, a craft that
leaves speeds up at that rate and jumps when it reaches that speed. The
player's own craft always keeps the original jump.

A mission can turn the speeds off with `use_hyperspace_speeds: false` in its
settings, and `mission_settings` can turn them off for every mission. See
[mission_settings](#mission_settings).

### headlights

Headlights are a light along the nose of the player's craft, for dark
places such as the Death Star. The game has a default light, and this
section changes it. Each key that the mod sets replaces the default value.

```yaml
headlights:
  position_m: [0, 0, 20]
  color: [0.944, 0.944, 1]
  power_w: 1314756
  angle_degrees: 25
  auto_turn_on: true
```

| Key | Meaning |
|-|-|
| `position_m` | Where the light is, in metres from the pilot's eye: X right, Y up, Z forward. The default is `[0, 0, 20]`. |
| `color` | The light's colour, linear. The default is `[0.944, 0.944, 1]`. |
| `power_w` | The light's power in watts, as for a Blender area light. 0 turns the headlights off. The default is 4000000. |
| `angle_degrees` | Makes the light a spot light that ends at this angle from the nose, at most 90. With 0, the light shines forward over a half sphere and fades towards the sides. The default is 40. |
| `auto_turn_on` | `true` (the default) turns the headlights on in the Death Star mission and in regions with no directional light. |

The light always points along the nose, and is never on in the hangar. If
a value is wrong, the game writes an error in the log and there are no
headlights.

A mission file can turn the headlights on with `headlights: true`. They are
then on while the player isn't in the hangar, whatever `auto_turn_on` says.
See [Missions](missions.md).

### object_limits

`object_limits` raises the number of objects that a mission can have.

```yaml
object_limits:
  craft_per_region: 3072
  player_projectiles: 128
  ai_projectiles_per_region: 1024
  explosions_per_region: 256
  radar_blips: 512
```

| Key | Meaning | Default |
|-|-|-|
| `craft_per_region` | The craft slots of each region. | 96 |
| `player_projectiles` | The shot slots of each player. Warheads use the slots from the ninth one on. | 12 |
| `ai_projectiles_per_region` | The shot slots of the AI in each region. | 64 |
| `explosions_per_region` | The explosion slots of each region. Each one comes with a debris slot. | 32 |
| `radar_blips` | The blips on each radar scope, at most 1024. | 48 |

Each value is a whole number from 1 up. A mission file can have the same
section. Its keys replace those of `flight.yaml` for that mission.

All the slots must fit in the game's table of 32768 objects. When they
don't, the game lowers the counts and writes a warning in the log. It
lowers the craft first, down to 96, then the AI's shots, down to 64, then
the explosions, down to 32, then the player's shots, down to 12. Missions
with many regions or players have less room.

The proving grounds keep their 36 craft slots, unless the mod has hangar
settings. Then they use `craft_per_region` like the other missions.

### formations

`formations` changes the formations that flight groups start and fly in.
Each key is a formation number, from 0 to 33. Formation 1 is Finger Four,
the formation of the wingman command of the same name.

```yaml
formations:
  1:
    slots: [[0, 0, 0], [-2, -2, -1], [4, -4, 2], [5, -5, 1], [-4, -4, 3], [-5, -5, 2]]
    divisor: 1
```

| Key | Meaning |
|-|-|
| `slots` | The six slots of the formation, from the leader's to the sixth craft's. Each slot is three numbers: to the side (positive is right), forward and up. |
| `divisor` | A number that the game divides the slot values by, other than 0. In the original game, most formations have 1 and Finger Four has 3. |

Each key is optional, and a formation keeps its original slots or divisor
when the key isn't there. The numbers are whole numbers from -32768 to
32767.

The slot values are sizes of the craft's model, not distances. The game
multiplies a value to the side by the width of the model, a value forward by
its length and a value up by its height. It then multiplies by the flight
group's formation spacing plus 1. At a spacing of 0, it adds half a width,
half a height, and a quarter of a length at the start of the mission or half
a length in flight. Then it divides by the divisor. So at a spacing of 0 and
with a divisor of 1, a value of 1 to the side is one and a half widths.

In flight, a craft keeps its place relative to the leader's slot, measured
with the size of the leader's model. At the start of the mission, each craft
uses the size of its own model. A craft that drops off a flight group flies
to the place of each slot to release a craft there, and for that place the
game doesn't divide by the divisor.

### projectiles

`projectiles` changes the values that the original game gives each weapon
type, for every craft. Each key is a weapon type name. See
[Weapons](reference/weapons.md#weapon-types) for the names and the original
values.

```yaml
projectiles:
  ion_pulse: {warhead_class: 2}
  turbolaser_green_medium: {power: 3000, speed_mglt: 800}
```

| Key | Meaning |
|-|-|
| `power` | The damage of a shot. |
| `speed_mglt` | The speed of a shot, in MGLT. |
| `life_seconds` | How long a shot lives: the whole seconds. The game counts 236 ticks for each second and keeps the result in 16 bits, so a life longer than 277 seconds wraps around to a short one. |
| `life_fraction` | The rest of the life, in 65536ths of a second. |
| `launch_offset_m` | How far ahead of its launcher a shot starts, in metres. |
| `warhead_class` | 0 for a laser. For a warhead, 2 makes the AI fire it at starships, platforms, freighters, containers, weapon emplacements and, in some missions, transports, and 1 at the other targets. |
| `score` | The score that a warhead hit gives. |
| `side` | `rebel`, `imperial` or `none`: the side whose craft fire this weapon type. |
| `side_model` | The weapon type that a craft of the other side fires instead. |
| `homing_profile` | The row of `homing_profiles` that a homing warhead uses, from 0 to 5. |

Each key is optional. The stats of a weapon profile that set `power`,
`speed_mglt`, `duration_ms`, `score`, `side` or `side_model` replace these
values, as they replace the original ones. See
[Weapon profiles](#weapon-profiles).

### homing_profiles

`homing_profiles` changes rows of the homing tables. Each key is a row from 0
to 5, with two lists of 7 numbers: `turn_rates`, how fast a homing warhead
turns, and `speed_rates`, how fast it changes speed. The warhead's homing
level picks the number in the row.

```yaml
homing_profiles:
  1: {turn_rates: [0, 512, 1024, 2048, 3072, 4608, 6144], speed_rates: [0, 25, 50, 100, 150, 200, 250]}
```

### hangar_crafts

`hangar_crafts` sets the craft that the hangar's **Switch Craft** menu
offers.

```yaml
hangar_crafts:
  fighters: [tie_fighter, tie_interceptor, tie_bomber, tie_advanced]
  all: [tie_fighter, tie_interceptor, tie_bomber, tie_advanced, assault_gunboat]
```

| Key | Used for | Default |
|-|-|-|
| `fighters` | Simulator missions, when the player's craft isn't in `transports`. Flight groups with optional craft category 2, "All Rebel Flyable" in mission editors. | X-wing, Y-wing, A-wing, B-wing, Z-95 |
| `transports` | Simulator missions, when the player's craft is in `transports`. Flight groups with category 3, "All Imperial Flyable" in mission editors. | Corellian transport, family transport, Millennium Falcon |
| `all` | Flight groups with category 1, "All Flyable" in mission editors. | the default fighters, then the default transports |

Simulator missions are the missions outside the campaign and the Proving
Ground. In the campaign and the Proving Ground, the optional craft category
of the player's flight group picks the list. This is how the original game
chooses. Despite their names in mission editors, categories 2 and 3 give
the fighters and the transports, not the Rebel and Imperial craft.

Each value is a list of object type names, in menu order. The player's
current craft is always first in the menu, so the list skips it. A list
can have at most 49 craft, and each one needs a craft record. A list that
is left out keeps its default. An empty list, `[]`, offers only the
player's current craft. These lists don't change categories 0 and 4:
category 0 offers no other craft, and category 4 offers the flight group's
own optional craft.

### camera

The `camera` section sets the enhanced camera. With it, the exterior
camera trails the craft's turns and looks at it from above, the cockpit
view sways with turns and speed changes, and the HUD shows in the exterior
view.

```yaml
camera:
  exterior_tilt: 10.0
  cockpit_sway: false
```

| Key | Meaning | Range | Default |
|-|-|-|-|
| `enabled` | Turns the enhanced camera on. | `true` or `false` | `true` |
| `exterior_lag` | The exterior camera trails the craft's turns. | `true` or `false` | `true` |
| `exterior_lag_strength` | How far the exterior camera turns for each radian of lag, in radians. | 0 to 2 | 0.47 |
| `exterior_lag_max` | The most that the exterior camera turns, in degrees. | 0 to 15 | 4.05 |
| `exterior_tilt` | How far above the craft the exterior camera looks from, in degrees. | -30 to 30 | 10 |
| `cockpit_sway` | The cockpit view sways with turns and speed changes. | `true` or `false` | `true` |
| `cockpit_sway_strength_m` | How far the eye moves for each radian of lag, in metres. | 0 to 0.5 | 0.122 |
| `cockpit_speed_sway_m` | How far the eye moves back for each MGLT of speed change, in metres. | 0 to 0.05 | 0.0041 |
| `cockpit_sway_max_m` | The most that the eye moves on each axis, in metres. | 0 to 0.25 | 0.061 |
| `lag_time` | How fast the lag and the sway catch up, in seconds. | 0.05 to 2 | 0.32 |
| `exterior_hud` | Shows the HUD and the reticle in the exterior view of the player's craft, in modern graphics. | `true` or `false` | `true` |

Without the section, the enhanced camera is off unless the player turns on
**Enhanced Camera** in the options. With the section, it is on, unless the
section has `enabled: false`. A missing key keeps its default.

The player's choices win over the mod. If the player turns **Enhanced
Camera** on or off in the options, that choice counts.

### camera_shake

The `camera_shake` section turns the camera shake of the player's
hyperspace jumps on or off, in modern graphics. The camera shakes a little in
the tunnel, and jolts when the craft comes out of hyperspace. A jump with the
`interdiction` look shakes more and jolts harder (see
[Missions](missions.md)).

```yaml
camera_shake:
  enabled: false
```

| Key | Meaning | Range | Default |
|-|-|-|-|
| `enabled` | Turns the camera shake on. | `true` or `false` | `true` |

Without the section, the camera shake is on. The player can turn it off with
**Camera Shake** in the options. The player's choice wins over the mod.

### cockpit_lights

The game blinks three warning lights in the cockpit, at the pilot's eye.
Modern graphics show each one as a point light. OpenXWA has default values
for these lights, and this section changes them. The game still decides
when each light is on and how it blinks.

```yaml
cockpit_lights:
  hull_critical:
    position_m: [0, 0.3, 0.6]
    color: [1, 0, 0]
    power_w: 20
  warhead_lock:
    position_m: [0, 0.3, 0.6]
    power_w: 15
```

The lights are:

| Light | When it blinks |
|-|-|
| `hull_critical` | The shields are down and less than a third of the hull is left. |
| `warhead_lock` | An enemy locks a warhead on the craft. |
| `beam_warning` | A tractor beam or a jamming beam targets the craft. |

Each light can have these keys:

| Key | Meaning |
|-|-|
| `position_m` | Where the light is, in metres from the pilot's eye: X right, Y up, Z forward. |
| `color` | The light's colour, as three linear values of 0 or more. |
| `power_w` | The light's power in watts, as for a Blender point light. 0 turns the light off. |

All the keys are optional. When you leave a key out, the light uses
OpenXWA's default value for it. If a light has a wrong value, the game
ignores all the keys of that light and writes an error in the log.

### vr_hands

In VR, the cockpit shows a hand where each of the player's controllers
is. OpenXWA has its own hand models. A mod can replace them with its own,
and this section says which models to use and how they sit on the player's
hand.

```yaml
vr_hands:
  left:
    model: vr_hand_left
    offset_m: [0, -0.03, -0.01]
    rotation_deg: [-90, 0, 0]
    tip_m: [0, 0, -0.096]
  right:
    model: vr_hand_right
    offset_m: [0, -0.03, -0.01]
    rotation_deg: [-90, 0, 0]
    tip_m: [0, 0, -0.096]
```

Each hand, `left` and `right`, can have these keys:

| Key | Meaning | Default |
|-|-|-|
| `model` | The name that the hand's model files start with, without a folder or an extension. | `vr_hand_left`, `vr_hand_right` |
| `offset_m` | Where the model's origin is on the hand, in metres, in the space of the grip pose. | `[0, 0, 0]` |
| `rotation_deg` | How the model is turned before it is moved by `offset_m`: degrees around X, then Y, then Z. | `[0, 0, 0]` |
| `tip_m` | The tip of the index finger of the pointing model, in metres, in the model's own space. The hand presses the cockpit's buttons from this point. | `[0, -0.128, -0.01]` |

A hand has up to three models in `flight/models`, one for each pose:

| File | When it is shown |
|-|-|
| `<model>_neutral.glb` | The hand is at rest. This file is required. |
| `<model>_point.glb` | The player touches the trigger, or the hand reaches for a [cockpit button](materials.md#cockpit-buttons). Without the file, the neutral model is shown. |
| `<model>_grasp.glb` | The hand holds the virtual stick or throttle. Without the file, the neutral model is shown. |

Each file is a [model](models.md) with one part and no animation. A mod
replaces a hand when it has the neutral model of that hand. The hand then
uses the mod's models and the mod's keys. Without that file, the hand uses
OpenXWA's own models and ignores this section.

The grip pose is where the player holds the controller, as OpenXR defines
it. Its origin is the middle of the closed hand. Its -Z axis goes through
the closed fingers, from the little finger to the thumb. Its X axis is
across the palm: into the palm on the right hand, and out of it on the left
hand. The fingers of an open hand point along -Y. A model that is built in
this space needs no `offset_m` and no `rotation_deg`.

All the keys are optional. If a hand has a wrong value, the game ignores
all the keys of that hand and writes an error in the log.

The player can hide the hands with **Show Hands**, or keep OpenXWA's own
hands by turning **Use the Mod's Hands** off, in the VR & Tracking options.

### particle_lights

The game gives the particle effects on objects, such as sparks and smoke,
a yellow-white light at their emitter. Modern graphics replace those lights
by group. OpenXWA has default values for each group, and this section
changes them.

```yaml
particle_lights:
  cockpit_sparks:
    color: [1, 1, 0.522]
    power_w: 40
    fade: true
  craft_damage:
    power_w: 0
```

The groups are:

| Group | What it lights |
|-|-|
| `cockpit_sparks` | Sparks from a hit through the shields. |
| `cockpit_smoke` | Smoke from a hit through the shields. |
| `player_craft_damage` | The other effects on the player's craft, such as sparks and fire where a hit lands on the hull. |
| `craft_damage` | The other effects on all other objects. |

Each group has these keys:

| Key | Meaning |
|-|-|
| `color` | The light's colour, as three linear values of 0 or more. |
| `power_w` | The light's power in watts, 0 or more, as for a Blender point light. 0 turns the light off. |
| `fade` | `true` makes the light dim to nothing over the effect's life. `false` keeps it at full strength until the effect ends, as in the original game. |

All the keys are optional. When you leave a key out, the light uses
OpenXWA's default value for it. If a group has a wrong value, the game
ignores all the keys of that group and writes an error in the log.

### backdrops

A backdrop flight group in a mission has a backdrop number. The original
game knows numbers 0 to 103. `backdrops.extra_planets` makes numbers 104
to 255 draw planets, each with its own image group.

```yaml
backdrops:
  extra_planets:
    - { ids: [104, 255], image_groups: [6304, 6455] }
```

`extra_planets` is a list. Each entry has:

| Key | Meaning |
|-|-|
| `ids` | A range of backdrop numbers, `[first, last]`, from 104 to 255. |
| `image_groups` | A range of image groups, `[first, last]`, with as many groups as `ids` has numbers. The first number uses the first group, the second number the second group, and so on. |

Each extra planet is drawn like planet backdrop 1 of the original game,
with the images of its group. Make the images of each group with an atlas
file in `resdata/atlas/`. See [Images](images.md) and
[Image groups](reference/image_groups.md).

An entry with a wrong range is ignored, with an error in the log. So is an
entry whose numbers overlap an earlier entry. Without the section, backdrop
numbers above 103 show nothing, as in the original game.

### suns

The `suns` section sets the procedural suns and their lens flare:

```yaml
suns:
  procedural_sun: true
  procedural_flare: true
  flare_intensity: 3
```

| Key | Meaning |
|-|-|
| `procedural_sun` | Backdrop suns draw a procedural disc and corona in place of their image. |
| `procedural_flare` | The sun that casts the shadows draws a procedural lens flare in place of the classic flare images. |
| `flare_intensity` | The flare's strength, from 0 to 10. |
| `brightness` | The brightness of the sun's disc and rays, from 0 to 100. |
| `core_brightness` | The light added in the sun's core, from 0 to 1000. |
| `flare_elements` | The shapes of the procedural flare. A list here replaces the whole default list. |

[Environments](environments.md) describes these keys and the flare shapes.

### speed_effect

The `speed_effect` section draws small streaks of dust around the camera,
in modern graphics. They show how fast the player's craft moves. The
game's own space debris is still drawn.

```yaml
speed_effect:
  brightness: 0.2
  particles: 256
```

| Key | Meaning | Range | Default |
|-|-|-|-|
| `enabled` | Turns the effect on. | `true` or `false` | `true` |
| `brightness` | The brightness of the streaks at full speed. | 0 to 1 | 0.2 |
| `particles` | The number of streaks in the box of dust around the camera, which is 165 m wide. | 0 to 1024 | 256 |

The streaks appear just above speed 0 and are at full brightness from
16 MGLT. They only show when the camera views the player's
craft, in the cockpit or from outside, and not in the hangar. Ships and the
cockpit hide them.

Without the section, the effect is off. With the section, it is on, unless
the section has `enabled: false`. A missing key keeps its default. Players
can change these keys in their `config.yaml`, and their values win over the
mod.

## hud.yaml

`flight/hud.yaml` changes the icons of each object type, the place of the
ammo icons, the target display, the target boxes, the radar blips and the
target readout.

```yaml
hull_icons:
  xwing: 1
  ywing: none
map_icons:
  xwing: 1
target_display:
  style: shaded
```

| Key | Meaning |
|-|-|
| `hull_icons` | The craft outline in the shield and hull display, by object type. |
| `map_icons` | The icon of each object type on the map. |
| `ammo_icons` | Where the warhead and countermeasure icons are, at the top of the HUD. |
| `target_display` | How the target display shows the target. |
| `target_boxes` | How the target boxes are drawn. |
| `radar` | How the blips on the radar scopes are drawn. |
| `target_readout` | The target's name, cargo, distance and damage bars next to its box. |

The HUD settings of one craft, such as its reticle and its HUD colours, are
in its model settings file. See [Craft](craft.md).

### Hull and map icons

`hull_icons` and `map_icons` map object type names to image numbers. The
number counts from 1 and goes up to 655. Hull icons come from image group
26000 and map icons from image group 14800. `none` gives the object type no
icon. An object type that the map doesn't list keeps its original icon.

To add new icons, replace the image group with an atlas that has more
images. See [Images](images.md) and
[Image groups](reference/image_groups.md).

### Ammo icons

`ammo_icons` sets where the HUD draws the warhead and countermeasure icons.
The icons are images 49 and 50 of image group 12000, counted from 1.

```yaml
ammo_icons:
  warheads: [286.7, 11.1]
  countermeasures: [340.8, 11.1]
```

| Key | Meaning | Default |
|-|-|-|
| `warheads` | The centre of the warhead icon. | `[272, 16]` |
| `countermeasures` | The centre of the countermeasure icon. | `[350, 16]` |

Each value is `[x, y]` in pixels of the original game's 640x480 HUD, from
its top left corner. x goes from 0 to 640 and y from 0 to 480. OpenXWA
scales this HUD to the window, so the icons keep their place in the HUD at
every HUD size.

In the original game, the icons stay 48 and 30 pixels from the centre of
the screen and 16 pixels from the top at every resolution, and only their
size grows. So the icons of XWAU and TFTC are drawn for XWAU's HUD scale
of 1.44. The importer writes their place at that scale.

### Target display

`target_display` sets how the target display draws the target.

`style: shaded` shows the lit model. This is the default.

`style: edges` shows only the model's edges, in the colour of the target's
IFF:

```yaml
target_display:
  style: edges
  edges:
    luminance: [0.33, 0.5, 0.16]
    contrast: 3
    colors: iff
    iff: [[0.01, 0.45, 0.01], [0.21, 0.01, 0.01], [0.01, 0.01, 0.21],
          [0.07, 0.03, 0.01], [0.07, 0.01, 0.01], [0.21, 0.01, 0.21]]
    friend: [0.01, 0.32, 0.01]
    foe: [0.32, 0.01, 0.01]
    other: [0.01, 0.01, 0.21]
```

With `edges`, every key of `edges` is required:

| Key | Meaning |
|-|-|
| `luminance` | The weights of red, green and blue when the game turns the shaded display into brightness, in sRGB values. |
| `contrast` | Scales the strength of the edges. 0 or more. |
| `colors` | `iff` colours the edges by the target's IFF. `friend_foe` colours them as friend or foe. |
| `iff` | Six colours, for IFF 0 to 5. |
| `friend` | The colour of a friendly target, with `colors: friend_foe`. |
| `foe` | The colour of an enemy target, with `colors: friend_foe`. |
| `other` | The colour of a target that has no IFF colour. |

Colours are linear, three numbers of 0 or more. With `edges`, a 6-pixel
border of the display stays empty, and the display is empty while the
target is dying. If a key is missing or wrong, the game writes an error in
the log and the display stays shaded.

### Target boxes

`target_boxes` sets how the boxes around the targets are drawn in the 3D
view, in modern graphics.

```yaml
target_boxes:
  line_width: 4
```

| Key | Meaning | Range | Default |
|-|-|-|-|
| `line_width` | The width of the box lines, in points: 1/1080 of the height of the 3D view. 0 keeps the original game's boxes. | 0 to 20 | 0 |

With a `line_width` above 0, the lines are centred on the box's edges, the
corners are 1/8 of the box's size, and the four corners are the same. A
very small box is drawn filled. The original game's boxes have lines of one
pixel of the game's 1920 × 1080 flight screen, so they get thin in a large
window.

### Radar

`radar` sets how the blips on the fore and aft radar scopes are drawn, in
modern graphics. The cockpit screens that show the radars show the same
blips.

```yaml
radar:
  blip_size: 4
  target_size: 8
```

| Key | Meaning | Range | Default |
|-|-|-|-|
| `blip_size` | The width of each blip, in points: 1/1080 of the height of the HUD, times the player's HUD scale. Above 0, each blip is a filled circle of its colour. 0 keeps the original game's blips. | 0 to 20 | 0 |
| `target_size` | The width of the yellow circle drawn over the current target's blip, in points times the player's HUD scale. It replaces the original game's small bracket. 0 keeps the bracket. | 0 to 20 | 0 |

The original game's blips are about one pixel of the game's 1920 × 1080
flight screen, so they get small in a large window. A wrong value is ignored,
with a warning in the log.

### Target readout

`target_readout` shows the current target's name, cargo and distance above
its box in the 3D view, and bars for its shields, hull and systems around
the box. Under the box of a capital ship's targeted component, it shows the
component's line from the CMD, such as `Shield Generator  75%`. It works in
modern graphics only.

```yaml
target_readout:
  text_size: large
  layout: horizontal
  overshield_color: [0.787, 0.319, 0.051]
```

Sizes are in points: 1/1080 of the height of the 3D view, so a point is one
pixel at 1080 lines. The text and bar sizes are also multiplied by the
player's HUD scale. The component box sizes aren't, because the boxes follow
the 3D view. Colours are linear, three numbers of 0 or more.

| Key | Meaning | Range | Default |
|-|-|-|-|
| `enabled` | Turns the target readout on. | `true` or `false` | `true` |
| `text_size` | The size of the text: the flight font at 10, 12 or 16 points. | `small`, `medium` or `large` | `medium` |
| `text_gap` | The space between the last line of text and the top of the box, in points. | 0 to 100 | 9 |
| `brighten_text` | Draws the text brighter and more saturated than in the CMD. | `true` or `false` | `true` |
| `name_colors` | `single` draws the whole name in the colour of the flight group. `cmd` draws it in the CMD's colours: one for the craft type and another for the flight group. | `single` or `cmd` | `single` |
| `bars` | Draws the shield, hull and system bars. | `true` or `false` | `true` |
| `layout` | `vertical` puts the shield bar on the left of the box, the hull bar on the right and the system bar under it. `horizontal` puts all three under the box. | `vertical` or `horizontal` | `vertical` |
| `bar_length_min`, `bar_length_max` | A bar is 70% of the box's width, but no shorter and no longer than these lengths, in points. | 1 to 1000 | 16, 140 |
| `bar_thickness` | The thickness of a bar, in points. | 1 to 50 | 7 |
| `bar_gap` | The space between the box and the bars, and between two bars, in points. | 0 to 100 | 4 |
| `bar_frame` | The width of the outline around each bar, in points. 0 draws no outline. | 0 to 10 | 0 |
| `shield_color` | The colour of the shield bar. | colour | `[0.0134, 0.214, 1]` |
| `overshield_color` | The colour of the shields above 100%. | colour | `[0.205, 0.933, 1]` |
| `hull_color_full`, `hull_color_half`, `hull_color_low` | The colour of the hull bar at 100%, 50% and 0%. The bar blends between them. | colour | green, yellow, red |
| `system_color` | The colour of the system bar. | colour | `[0.604, 0.214, 1]` |
| `component_box_min`, `component_box_max` | The smallest and largest size of the box of a capital ship's targeted component, in points. 0 means no limit. | 0 to 1000 | 20, 150 |
| `component_pulse` | The box of a capital ship's targeted component shrinks to 70% and jumps back, once a second. | `true` or `false` | `true` |
| `hidden_within_m` | Hides the readout where the 3D scene is closer than this many metres, such as behind the cockpit frame. 0 shows it over the cockpit. | 0 to 1000 | 25 |

The readout shows only when the CMD shows the target. When the CMD is off,
or a hit has knocked out the targeting computer, the readout goes away and
the original game's HUD shows. Like the CMD, it shows the cargo, the bars
and the component line only once the target is identified. The component
line shows when the component's box is in view, even when the target's box
isn't. The bars go
away while the target is dying. The system bar shows only when the systems
are damaged.

Without the section, the target readout is off unless the player turns on
**Target Readout** in the options. With the section, it is on, unless the
section has `enabled: false`. A missing key keeps its default. A wrong value
is ignored, with a warning in the log. When a maximum is below its minimum,
the game uses the minimum for both.

The player's choices win over the mod. If the player turns **Target
Readout** on or off in the options, that choice counts.

## sounds.yaml

`flight/sounds.yaml` gives object types their own sounds, such as engine,
weapon and explosion sounds. The sounds are grouped in banks. Each bank
plays at one moment of the game, such as when a craft fires or when the
player's craft enters hyperspace. [Sound banks](reference/sound_banks.md)
lists the banks and when each one plays.

```yaml
banks:
  interior:
    sounds:
      xwing: {file: 'Wave/Custom/XwingEngine.wav', volume: 76, distance_m: 200}
      awing: {silent: true}
  weapon:
    sounds:
      xwing:
        rebel_laser: {file: 'Wave/Custom/XwingLaser.wav', volume: 70}
        turbolaser_red: {file: 'Wave/Custom/RedTurbolaser.wav'}
  hangar_ambient:
    sounds:
      imperial_star_destroyer2:
        - {file: 'Wave/Custom/HangarHum1.wav'}
        - {file: 'Wave/Custom/HangarHum2.wav'}
  sounds:
    sounds:
      map_exit: {file: 'Wave/Custom/MapExit.wav', volume: 80}
  weapon_range:
    sounds:
      isd_turbolaser_near: {file: 'Wave/Custom/IsdNear.wav', distance_m: 50}
```

The sound files in these examples are new files in the mod's
`game/WAVE/Custom/` folder. See [Entries](#entries).

The file needs a `banks` map. Each key of `banks` is a bank name, and each
bank has these keys:

| Key | Meaning |
|-|-|
| `sounds` | The bank's entries. |
| `unlisted` | What plays for an entry that the bank doesn't list. `stock` (the default) plays the original game's sound. `silent` plays nothing. |

A bank that the file doesn't have plays the original game's sounds.

If the file has no `banks` map, the game writes an error in the log and
ignores the whole file.

### Entries

An entry is a sound or a silent entry:

```yaml
xwing: {file: 'Wave/Custom/XwingEngine.wav', volume: 76, distance_m: 200}
awing: {silent: true}
```

| Key | Meaning |
|-|-|
| `file` | The sound file, as a path in the game folder, such as `Wave/Custom/XwingLaser.wav`. |
| `volume` | From 0 to 255. The default, 127, plays the file at its own level, and lower values play it quieter. The game never plays a sound louder than its file. Values above 127 keep a sound at full level when the player's volume settings or the distance would make it quieter. |
| `distance_m` | How far the sound carries, in metres, from 0 to 1599.98. The default is 200. See below. |
| `silent` | `true` makes the entry play nothing. A silent entry has no `file`. |

The sounds of objects fade with the distance from the player. With 3D sound
off, which is the game's default, a sound fades to a quarter of its volume
at `distance_m`, plays at an eighth from twice `distance_m`, and is silent
from four times `distance_m`. With 3D sound on, it is silent from twice
`distance_m`.

To add a new sound, put it in the mod's `game/` folder under `WAVE/`,
such as `game/WAVE/Custom/Alarm.wav`, and name it `Wave/Custom/Alarm.wav`.
See [Replacing original game files](mod_folder.md#replacing-original-game-files).

A silent entry is different from an entry that the bank doesn't list. A
silent entry always plays nothing. An unlisted entry plays what `unlisted`
says.

The banks can hold 16384 entries in all. Silent entries count, and so does
each bank with `unlisted: silent`.

### How each bank is keyed

| Banks | Keys of `sounds` | Value |
|-|-|-|
| `canopy_opening`, `engine_slowing`, `engine_wash`, `enter_hyperspace`, `exit_hyperspace`, `fly_by`, `hyper_abort`, `hyper_end`, `hyper_start`, `hyper_zoom`, `interior`, `s_foil`, `shuttle_blast_off`, `shuttle_shut_down`, `shuttle_take_off`, `starship_ambient`, `take_off` | object type | an entry |
| `weapon` | object type of the craft that fires | a map from weapon sound group to entry |
| `hangar_ambient` | object type of the hangar's command ship | a list of 1 to 10 entries |
| `weapon_explosion` | object type of the craft that fired the weapon that explodes | a list of 1 to 8 entries |
| `sounds` | `player_targeted`, `map_enter`, `map_exit`, `turret_switch` or `target_select` | an entry |
| `weapon_range` | names that you choose | an entry |

In the `weapon` bank, the sound of each shot depends on the craft that
fires and on the weapon sound group of the shot. For example, the
`turbolaser_red` group also plays for the light, medium and heavy red
turbolasers. [Weapons](reference/weapons.md#weapon-sound-groups) lists the
groups.

In the list banks, the game picks one entry at random each time. In
`weapon_explosion`, a sound doesn't repeat until half of the list has
played. An entry with an error is left out of its list.

The `weapon_range` bank holds sounds with names that you choose. Names use
lower-case letters, digits and `_`. The bank doesn't use `unlisted`. A
model's `sound.weapon_ranges` setting lists some of these names for a
weapon type. Each shot of that weapon type from the model's craft then
plays one of them, chosen at random. See [Craft](craft.md).

For the cockpit, fly-by, engine wash, take-off, hyperspace and weapon
sounds, a model's `sound` settings take priority over the banks. See
[Craft](craft.md).

The `starship_ambient` bank only plays with the `starship_ambient_sounds`
rule in `flight.yaml`.
