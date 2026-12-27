# DualSense

Everything here is in `F1 > FEEDBACK` and applies at once. It works for player one, with a DualSense or DualSense
Edge, over USB or Bluetooth, on both game versions. *PlayStation / other controllers* on the Controllers page must be on (the default).

If Steam Input or DS4Windows hides the controller from other programs, the game cannot use these features.

## Haptics

`DualSense haptics`: Off (default), Light, Medium, Strong. Choosing a strength plays an eight-second sample.

| You feel | It means |
| --- | --- |
| Left or right | Which side's wheels |
| High buzz | Front tyres. When sliding: the car pushes wide |
| Low rumble | Rear tyres. When sliding: the rear is coming round |
| Slow, hard beats | A locked wheel |
| Buzz that rises in pitch | Wheelspin |
| Short jolt, first high, then low | A kerb or bump under the front wheel, then the rear one |
| Constant roughness | Wheels on grass, sand or a kerb |
| Knock | Gear change: one sharp knock up, a softer double one down |
| Thud | A hit, on the side it came from, or a landing |
| Soft hum | The engine, on the grid only |

A car that rolls quietly is silent. So are menus, pauses, replays and races the AI drives for you.

Over **USB**, Windows treats the controller as a sound device with four channels, and the haptics are two of them. If
nothing is felt, open Windows' sound settings for *Wireless Controller* and make sure it is set to Quadraphonic, not
Stereo, and that its volume is up. The game's log says `[haptics]` and why.

## Other controllers

`SDL controller vibration`: Off (default), Game or From the car. *From the car* plays the same things on the two motors
of an Xbox, DualShock 4, Switch or other controller: the front tyres on the small motor, the rear ones on the large one,
with kerbs, gear changes, landings and hits. In the settings file: `sdl_rumble = "car"`.

## Menu vibration

`Menu vibration`: Off, Light (default), Medium or Strong. The controller ticks at each step in the `F1` page and a little
firmer when something is chosen. A press that changes nothing is not felt. It works with every controller that can
vibrate, also with the game's vibration switched off. A PlayStation controller over **Bluetooth** needs one of the other
settings on the page as well (triggers, haptics, lights or vibration): they switch on the reports it takes vibration in,
and the menu alone does not do that. In the settings file: `menu_haptics = "light"`. The launcher's window ticks the same way
and has the setting under Settings > Controls.

## Triggers

`DualSense triggers`: Off (default), Fixed, Responsive. `DualSense trigger strength`: Low, Medium, Strong.

Responsive, in races: the brake firms up along its travel, pulses when ABS works or a tyre is at its limit, and beats
slowly when a wheel is locked. The throttle has a light weight, flutters with wheelspin, kicks once on a gear change
and stutters when the engine has been on the limiter for a moment. If your triggers change gears instead, the game
notices after two or three shifts and makes them click.

## Lights

`DualSense lights`: Normal (default) or Rev counter. The light bar goes from green to red with the engine and the five
small lights fill from the middle. They blink when it is time to shift.

## Settings file and switches

`[input]` in `gt5p_settings.toml`: `dualsense_haptics = "medium"`, `dualsense_lights = true`,
`adaptive_triggers = "responsive"`, `adaptive_trigger_strength = "strong"`.

| Switch | |
| --- | --- |
| `PAD_DS_HAPTICS=0..3`, `PAD_DS_LIGHTS=1` | The settings above |
| `PAD_MENU_HAPTICS=0..3` | Menu vibration (1); `0`: none, as before 0.8.9 |
| `PAD_MENU_CLICK=0` | Plain vibration for it, instead of a click on a DualSense over Bluetooth |
| `PAD_DS_CAR=0` | Triggers go by the game's vibration level, as before 0.8.3 |
| `GT5P_CAR_DATA=0` | The car is not read at all: no haptics, lights or telemetry |
| `PAD_FEEDBACK_TRACE=1` | Log what is sent to the controller |
| `GT5P_CAR_TRACE=<file>` | Record the car; `scripts/test/ds_feel.py --trace <file> --wav out.wav` renders it |

## Dashboards, bass shakers and motion rigs

`GT5P_TELEMETRY=dirt` sends the car's data over UDP in DiRT Rally's format (extradata 3, port 20777), which SimHub and
most such programs read. `GT5P_TELEMETRY=outgauge` uses Live for Speed's (port 4444). It goes to this PC only, unless
an address follows: `GT5P_TELEMETRY=dirt,192.168.1.20:20777`. Laps, position and fuel are not sent.

Credit: how the car is read, and the idea of a voice for each wheel, come from
[gt5-recomp](https://github.com/MormonFTP-hub/gt5-recomp) (MIT; notice in `third_party_notices/`).
