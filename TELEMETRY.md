# UDP telemetry

Telemetry is off by default. In the user `config.yaml`, set:

```yaml
telemetry:
  enabled: true
  server: "127.0.0.1"
  port: 20777
  format: json
  continuous: false
```

`server` is an IPv4 address. `format` accepts `json` or `simplified`.
JSON uses flat, case sensitive keys and string values, including numeric
values. Simplified output uses one `section|key:value` line per field.
Sparse mode sends changed fields for 200 ms (500 ms for player names).
Continuous mode sends all available fields on each rendered flight frame.
Firing events remain enabled for 200 ms after the last observed shot.
Target loss sends cleared target values once. Reacquiring a target sends its
current values even if it is the same target as before.

The flight task samples after remote player render smoothing and before
rendering. Hangar frames sample only `status.hangar` so uninitialized flight
objects are never read. The socket closes at application exit.

## Field mapping

The JSON column gives the exact key after the `XWA.` prefix.
The simplified column gives the complete
line key before the colon. Names are taken from the mission flight group and
its craft number when available.

| JSON key | Simplified key | OpenXWA source |
|---|---|---|
| player.shipname | player\|name | Flight group name and craft number |
| player.crafttypename | player\|crafttypename | `g_modelDefs[modelDefIndex].longName` |
| player.shortcrafttypename | player\|shortcrafttypename | Model `shortName` |
| player.speed | player\|speed | Local mobile object's speed, scaled as in the flight HUD |
| player.throttle | player\|throttle | `throttleSpeed` as a percentage of 65535 |
| player.ELSlasers | player\|elslasers | `laserRedirect` |
| player.ELSshields | player\|elsshields | `shieldRedirect` |
| player.ELSbeam | player\|elsbeam | `beamLevel` |
| player.s-foils | player\|sfoils | `sFoilState` |
| player.shielddirection | player\|shielddirection | `shieldDistribMode` |
| player.shieldfront | player\|shieldfront | `shieldFront` as a percentage of combined shield capacity |
| player.shieldback | player\|shieldback | `shieldRear` on the same scale |
| player.hull | player\|hull | Remaining `hullMax - hullDamage` as a percentage |
| player.shake | player\|shake | Unavailable: hyperspace shake angles are local rendering calculations. No persistent per-axis displacement matches the reference sum of absolute offsets. |
| player.beamactive | player\|beamactive | `beamActive` |
| player.undertractorbeam | player\|undertractorbeam | `beamEffectAccum[1]` is nonzero |
| player.underjammingbeam | player\|underjammingbeam | `beamEffectAccum[2]` is nonzero |
| player.activeweapon | player\|activeweapon | Selected mode and launcher or cannon group kind |
| player.laserfired | player\|laserfired | Changes in local laser and ion shot counters, held for 200 ms |
| player.warheadfired | player\|warheadfired | Changes in local `warheadsFiredCount`, held for 200 ms |
| player.yaw_inertia | player\|yaw_inertia | Unavailable: reference cockpit/VR inertia |
| player.pitch_inertia | player\|pitch_inertia | Unavailable: reference cockpit/VR inertia |
| player.roll_inertia | player\|roll_inertia | Unavailable: reference cockpit/VR inertia |
| player.accel_inertia | player\|accel_inertia | Unavailable: reference cockpit/VR inertia |
| player.abs_yaw | XWA.player\|abs_yaw | Unavailable: reference VR platform orientation |
| player.abs_pitch | XWA.player\|abs_pitch | Unavailable: reference VR platform orientation |
| player.abs_roll | player\|abs_roll | Unavailable: reference VR platform orientation |
| target.name | target\|name | Target flight group name and craft number |
| target.IFF | target\|IFF | Target mobile object's `iff` |
| target.shields | target\|shields | Combined shield banks as a percentage of capacity |
| target.hull | target\|hull | Remaining hull percentage |
| target.sys | target\|sys | Remaining system strength, accounting for disabled subsystems |
| target.dist | target\|dist | World position distance in kilometres |
| target.cargo | target\|cargo | Mission cargo name or craft special cargo name |
| target.subcmp | target\|subcmp | Unavailable: selected component index has no equivalent reference display text |
| status.hangar | status\|hangar | `g_inHangarReady` |
| status.location | status\|location | `hyperspacePhase`: space, hyperentry, hyperexit, hyperspace |

Unavailable fields are omitted. The reference's internal target short name
is not emitted by its UDP implementation. Flight orientation is available as
the object's Q16 yaw, pitch and roll, but those angles do not represent the
reference's VR platform orientation. Similarly, input smoothing and flight
rates do not represent the reference's cockpit inertia.
