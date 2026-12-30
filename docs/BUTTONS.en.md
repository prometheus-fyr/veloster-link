# Button signals

*(Korean: [BUTTONS.md](BUTTONS.md))*

Which message each of this car's buttons arrives as inside the unit. It comes from reversing the stock programs; **unless stated
otherwise it has not been checked by pressing the button in the car yet.** All of these are IPC messages (`0x8096`) to the launcher's
(kronos) window, which our key hook sits on.

## Unit panel — command `0x33`, from 6 (the launcher itself)
The launcher's `KeyThread` reads the button chip and sends its own window `{button number, state}`, 2 bytes. The unit has 8 button tables
for different cars; this is table 1, the one that matches this car. What the state byte means is not known yet.

| Button | Number | Chip code | In CarPlay |
|---|---|---|---|
| FM/AM (one button) | 0 | 0x03 | Radio app (Ultra) |
| MEDIA | 5 | 0x04 | Music |
| DMB | 4 | 0x07 | the CarPlay screen (the slot in use today) |
| Current position | 10 | 0x08 | Maps |
| Destination | 11 | 0x0D | Maps |
| Route menu | 12 | 0x0E | Maps |
| PHONE | 9 | 0x0C | Phone |
| SEEK/TRACK right / left | 19 / 20 | 0x05 / 0x06 | next / previous track |
| the same, held / released | 21, 22 / 23 | 0xA5, 0xA6 / 0xD5 | |
| Info/setup | 15 | 0x01 | stays stock |
| TUNE knob left / right / press | 25 / 26 / 27 | 0x09 / 0x0A / 0x0B | move through lists, select (dial) |
| (in the table, apparently not in this car) clock | 16 | 0x02 | |
| Volume knob, power | — | — | handled by the MICOM; not in the launcher's button table |

On the stock screens the TUNE knob appears to step through radio frequencies or lists. CarPlay supports a dial, so it becomes useful.

We once noted the panel's track buttons as "not blockable". That judged by the `0x805a` notification only. The notification cannot be
blocked, but the hook gets the `0x33` message first, so blocking should work.

## Steering wheel — command `0x6E`, from 2 (phoenix)
| Button | Value (number in the log) | Note |
|---|---|---|
| Track previous / next | 1, 2 (301, 302) | confirmed in the car. The launcher's code names 1 next and 2 previous, so check the direction again |
| MODE | 3 (303) | confirmed in the car. Switches the source |
| Volume | — | handled by the MICOM |
| Voice / call end / call | 7 / 8 / 9 (307–309) | confirmed in the car |

## Climate
The climate buttons go to the **climate controller**, not to the unit. The unit only gets the result ([CLIMATE-BRIDGE](CLIMATE-BRIDGE.en.md)).

| Button | What the unit gets |
|---|---|
| CLIMATE | venus sends the launcher `0x6C` (from 0x13) → it looks possible to catch it and go to the climate app |
| Temperature, fan, MODE (airflow), A/C, AUTO, OFF | the resulting values |
| Windshield | the defrost lamp and the airflow |
| Recirculation | a value, but which number means recirculation is unknown |
| Rear window heater | nothing; the vehicle controller does not pass it on |
| Seat heating / ventilation | nothing; the vehicle controller does not pass it on |

## Checking it in the car
With a USB stick in, the hook that is installed now already writes a number to `cphook_log.txt` at every press. Press the buttons in the
order of the table, two seconds apart, and compare. For the climate buttons use `tools/climprobe`.
