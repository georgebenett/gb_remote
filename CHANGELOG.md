# Changelog

## Unreleased

Fixes
- The config tool can start a remote that was switched off while plugged in. Before, only the button could.

## 3.1.2

Bundles receiver v3.1.0, unchanged.

Changes
- New charging screen: the logo fills up with the battery, with a light running through it while it charges. It says when the remote is fully charged.

Fixes
- A remote that had charged for more than 5 minutes no longer switches itself off right after the config tool starts it.

## 3.1.1

Bundles receiver v3.1.0, unchanged.

Fixes
- The screen could freeze during a ride, rarely, until the remote was restarted. The levers run apart from the screen.

## 3.1.0

Bundles receiver v3.1.0.

Safety
- Receiver: after a lost link the rider can brake harder than the automatic brake, and the board only drives again once the throttle has been released.
- Receiver: a remote that switches off while the board rolls no longer leaves it coasting; the board brakes.
- Receiver: a remote that connects right at power-on always gets the lost-link check.

Fixes
- A remote that went flat no longer switches itself off again after it has been charged.
- The battery is still read correctly after the throttle sensor input recovers from an error.
- The speed unit from the config tool reaches the screen only if it was saved.
- Receiver: when the VESC goes silent the speed drops to zero instead of freezing, distance stops counting, and it recovers without a restart.
- Receiver: BMS packs with one temperature sensor are read.
- Receiver: the setup page says when pairing failed, and its Wi-Fi turns off if a remote connects while it starts.

## 3.0.14

Bundles receiver v3.0.14.

Safety
- After a calibration or a new connection, the throttle stays neutral until the lever has been at rest once, so a lever still held never launches the board.
- A failed calibration holds the throttle at neutral until one passes (was: the previous calibration stayed active). A reboot brings back the last saved one, and the "not calibrated" warning shows meanwhile.
- Receiver: an announced power-off no longer trips the throttle-timeout failsafe or assist push.

Fixes
- Receiver: no longer reboots while it has a bonded remote that is not connected, or when that remote disconnects (since 3.0.9).

Changes
- Receiver: crashes are saved so the config tool can send them in.

## 3.0.13

Bundles receiver v3.0.13.

Changes
- New GB Engineering logo on the boot screen.
- Receiver: finds a BMS that was asleep at power-on, in either wiring order, and reports exact cell voltages.

## 3.0.10

Bundles receiver v3.0.9.

Safety
- Throttle/brake trim is removed and a saved one is ignored: the receiver coasts only on exactly neutral, so any trim made the board drive or brake with the throttle released. USB trim commands answer `NOT_SUPPORTED`, reads report 0.

## 3.0.9

Bundles receiver v3.0.9.

Fixes
- A bonded remote now bonds to a newly paired receiver: the receiver advertises the remote's MAC and the remote connects when it sees its own.

## 3.0.8

Bundles receiver v3.0.8.

Safety
- Low remote battery cuts throttle but keeps the brake (was: neutral, which also blocked braking).
- Receiver name must match exactly; the remote only connects to bonded receivers outside a pairing window.
- Throttle and commands are sent only on encrypted links; the settings sent on connect now reach the receiver.
- Calibration is applied atomically and only once saved.

Fixes
- USB serial reads no longer crawl at ~50 B/s.
- NVS errors no longer abort; settings load once into RAM.
- Haptic requests no longer block or get dropped.
- Telemetry decode free of signed-shift UB; read_coredump.sh reads the right partition.

Changes
- Shared `gb_protocol.h` with gb_receiver; USB `CMD_START_PAIRING` (0x30) and `CMD_FORGET_RECEIVERS` (0x31).
- `build.sh <variant>`, releases built in CI from a pushed tag (`release.sh`).
- Dynamic frequency scaling; backlight fades in hardware; UI updates on LVGL timers.
- Snake easter egg is off unless `CONFIG_GB_SNAKE_GAME` is set.
- License: PolyForm Noncommercial 1.0.0.

## 3.0.7

Bundles receiver v3.0.7. Earlier history: `git log`.
