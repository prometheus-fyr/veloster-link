# Climate in CarPlay — design of a bridge on the dongle

> **Abandoned (2026-12-30).** This branch will not be merged into `main`. The stock unit has no way to control the climate (found by
> decoding the vehicle controller's firmware), and for display alone the car's own climate screen is enough. Kept only as a record of
> the research. Never tried with a dongle, an iPhone or the car.

*(Korean: [CLIMATE-BRIDGE.md](CLIMATE-BRIDGE.md))*

**State: draft design.** The unit-side decoder, mock data and the conversion are written and tested on a PC. The bridge itself does
not exist yet. Nothing has been checked on the unit, a dongle or an iPhone. Background: [VEHICLE-DATA](VEHICLE-DATA.en.md).

## Structure
```
car CAN - phoenix - shared memory - cpview -- USB -- [bridge] - OCBM - Wi-Fi - iPhone
                                (decode, message)  (known messages <-> OCBM, climate answers)
```
- The dongle runs [OCBM](https://github.com/lvalen91/ocbm) instead of Carlinkit's programs. OCBM does authentication, pairing and
  the CarPlay session.
- The **bridge** takes the place of `ocbmd`, the part of OCBM that owns USB. It speaks today's Carlinkit messages to the unit, so
  `cplink` stays almost as it is.
- The climate answers come from [LIVI](https://github.com/f-io/LIVI)'s vehicle-state code (GPL-3.0).

| Job | How | Still open |
|---|---|---|
| Picture | the H.264 from OCBM's on-box decrypt mode (`OCBM_FWD_ENC=0`) as `0x06` | no record of it tested wireless; the codec must be held to H.264 |
| Sound | decode AAC-LC/ELD on the dongle, send as `0x07` | CPU headroom of the dongle |
| Touch, keys, microphone, night | `0x05`, `0x08`, `0x07` into OCBM's inputs | — |
| Climate | message below → LIVI's code → OCBM's data channel (`CH_DATASTREAM`) | iOS 26 or later |

## The unit's climate data
phoenix puts it into `DatcRcvSharedMemory` (96 bytes); venus, the stock climate screen, reads it. There are 8 slots of 12 bytes:
frame number (2, from 0x84A1), length (1), data (8), one unused. The table comes from venus' decoder, debug texts and drawing
code. Bits are written `high-low`.

| Frame | Byte | Content |
|---|---|---|
| 84A2 | 0 / 4 | driver / passenger temperature in °C: value ÷ 2 + 16. 2 = LOW, 0x20 = HIGH |
| | 2 / 6 | the same in °F: value + 60. 2 = LOW, 0x1E = HIGH |
| 84A3 | 0 (7-4) | unit: 0 = °C. The unit's own setting as remembered by the MICOM, not the climate controller's value |
| | 0 (3-0) | airflow: 1 face, 2 face+floor, 3 floor, 4 floor+windshield, 5 windshield, 6 automatic defog |
| | 1 (1-0) | AUTO |
| | 1 (3-2) | intake. Which value means recirculation is unknown → not sent |
| | 2 (1-0) | A/C |
| | 3 (6-4) | operation: 1 on, 3 self test, 7 no value. Anything else is taken as off |
| | 3 (1-0) | separate zones (DUAL) |
| | 4 (5-4) | front defrost lamp |
| | 7 (3-0) | fan: 1–9 → level 0–8 |
| 84A5 | 0 (5-4) | power: shown on the screen only when 3 |
| 84A7 | 0 / 2 | outside temperature: °C = value ÷ 2 − 41, °F = value − 42. 0xFE is "- -" |

Inferred, so to be checked in the car: the value when switched off, whether the fan level is off by one, and what DUAL means.

Filtered out by the MICOM, so they never reach the unit: the passenger temperature (only bytes 0 and 2 of 84A2 are filled), and seat
heating/ventilation and the rear window heater (only byte 0 of 84A5 is sent).

### Other data already sent, or possible
| Data | On the unit | To the dongle |
|---|---|---|
| Day/night | decided by the key hook | commands 16 / 17 (implemented) |
| GPS | `POSITIONINFO` | `0x29` (only the read-only probe exists) |
| Outside temperature | 84A7 above | inside the climate message |

## Climate message (unit → bridge)
Carlinkit header with a type of our own, `0x56`. The stock dongle does not know it, so it is sent **only to a dongle that has
announced the bridge**. 20 bytes, little endian, sent when something changes and when a phone connects.

| At | Content |
|---|---|
| 0 | version (1) |
| 2 | which values are known (u16 bits): power 1, AUTO 2, A/C 4, DUAL 8, defrost 16, airflow 32, fan 64, driver 128, passenger 256, outside 512 |
| 4 – 8 | power, AUTO, A/C, DUAL, defrost |
| 9 | airflow: face 1, floor 2, windshield 4, added up |
| 10 | fan 0–8 |
| 12 / 14 / 16 | driver / passenger / outside temperature (0.1 °C, i16) |
| 18 / 19 | driver / passenger: 1 = LOW, 2 = HIGH |

## CarPlay Ultra
It uses the same climate data, plus a theme and a second (cluster) screen. So **climate in the dock of ordinary CarPlay comes first,
and Ultra is an option on top**.
- Ordinary: the dock area and `displayPanels` have to be announced for climate to show. In OCBM's tests the data alone showed
  nothing.
- Ultra: also needs the theme, `uiSync`, the cluster screen and file transfer. The car must be forgotten on the phone and paired
  again.
- Ultra sends two pictures. The bridge takes the cluster one and drops it. Whether the theme fits 800×480 is unknown.
- LIVI's description of the car is about 62 kB. OCBM has refused a 67 kB configuration, so items this car lacks are to be removed.

## Control from the phone — not possible with the stock unit
When the phone asks for another temperature there is no way to pass it to the car; **the car's own value is reported back**. This comes
from decoding the programs and the firmware (5.3.62.4) of the vehicle controller (MICOM, V850), not from a test in the car.

- The only thing phoenix sends towards the climate system is the temperature unit (°C/°F, `SendDatcTempUnit`, MICOM command `0x4A1`).
- The MICOM turns `0x4A1` into CAN message `0x501`. All that message carries is three 16-bit values (stock fills them with ones; meaning
  unknown) and 2 bits for the unit. It has no place for temperature, fan, airflow, AUTO, A/C or off.
- The MICOM's list of messages to send is fixed at 25. The climate control message of the public 2015 Hyundai CAN definition
  ([hyundai_2015_mcan.dbc](https://github.com/BogGyver/opendbc)), `HU_DATC_E_02` (0x34), is not among them. The firmware for both models
  (N01, N36) is the same in this.

What is left is changing the MICOM firmware or adding a separate device on the CAN bus. The first can ruin the unit, and for either it
is not known whether this car's climate controller accepts such commands at all. Outside this design.

## Trying it (without car or dongle)
```bash
gcc -o datcdump tools/climate/datcdump.c app/cplink/cpdatc.c
python3 tools/climate/test.py ./datcdump               # mock -> the unit's decoder -> message
python3 tools/climate/mockdatc.py drive.datc
./datcdump < drive.datc | tools/climate/livi_check.sh <LIVI folder> <work folder> ultra   # what the iPhone would hear
```
The mock only shows that our reading agrees with itself. `tools/climprobe` compares it with the car: parked, engine on, start it
from the USB stick, change temperature, fan, A/C, AUTO, airflow and off one at a time, then look at `climprobe_log.txt`.

## Order
1. Check the values in the car with `climprobe`
2. Picture, sound and touch with the stock dongle, as the baseline
3. Build for the dongle; check size and speed — if this fails, stop here
4. The bridge: picture, sound, touch → climate in ordinary CarPlay → Ultra

Note: LIVI's temperature range is 16–28 °C, so this car's HIGH (32 °C) is cut to 28, and its fan has 7 steps, so level 8 becomes 7.
To be changed when the code is taken over.

## Sources
Based on LIVI by Lasse Heitgres (https://github.com/f-io/LIVI) — `tools/climate/livi_check.sh` takes this code for testing (it is
not in this repo). OCBM's documents were read as of 2026-12-22.
