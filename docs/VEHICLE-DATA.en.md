# Handing car data to CarPlay — day/night, GPS, climate

*(Korean: [VEHICLE-DATA.md](VEHICLE-DATA.md))*

What the unit knows about the car, and how much of it can reach CarPlay. The unit side comes from reversing the stock
programs, the dongle side from reading public material ([sources](#sources)). **Unless stated otherwise, nothing here has been
confirmed on the unit or with a dongle yet.**

| Data | Reading it on the unit | Sending it to the dongle | State |
|---|---|---|---|
| Day/night | yes | commands 16 / 17 | implemented, not checked in the car |
| GPS position | possible | message 0x29 | `cpview` sends it every second; whether the map uses it is not checked |
| Climate | looks possible | **no place for it** | only drawing it ourselves is left |
| Outside temperature | looks possible | no way in found | looked into only |
| Screen brightness | — | not needed | the unit dims its LCD itself |
| Volume | — | not needed | the unit does it at the amplifier; telling the phone too could lower it twice |

## Day/night
With the display setting on "auto" the launcher (kronos) takes it as night when **the lights are on and the light sensor is dark
too**. A fixed day or night setting is followed. The key hook decides by the same rule and tells cpview. The launcher ignores
phoenix's DAY/NIGHT/FOG messages, so we do as well. [CPLINK](CPLINK.en.md) says when it is sent to the dongle.

## GPS position
**The unit.** The positioning process (jupiter) reads the GPS receiver, corrects it with the gyro and the speed pulses (dead
reckoning, DR) and publishes the result in shared memory.
- It is called `POSITIONINFO`, 0x90 bytes, and is updated only after the navigation has asked for it.
- The request is message 0x8096 to the jupiter window: sender 0x14 (navigation), command 0x47 for on, 0x48 for off. This
  switches it on without map and navigation (checked on the unit).
- The similarly named `POSITIONDRV` (12 bytes) carries the odometer pulses, not the position.
- jupiter owns the GPS port (COM3); do not open it.

| Offset | Type | Content |
|---|---|---|
| 0x00 | u16 | jupiter sets it to 1 when it writes. On the unit it always read 0 (the navigation probably clears it), so do not rely on it |
| 0x08 / 0x10 | double | GPS longitude / latitude (degrees × 10⁷) |
| 0x18 / 0x20 | double | GPS heading (degrees × 10) / speed (m/s × 10) |
| 0x28 – 0x40 | 4 doubles | DR longitude, latitude, heading, speed (same units) |
| 0x48 | i16 | altitude (m) |
| 0x4a | char | `A` position found, `V` not found |
| 0x74 – 0x7a | u16, 5 × u8 | UTC year, month, day, hour, minute, second |
| 0x7c / 0x80 | float | HDOP / PDOP |

The coordinates are taken to be WGS84: next to a phone they were within tens of metres ([STATUS](STATUS.en.md)). The DR value was closer
to the phone than the GPS one.

**The dongle.** Message 0x29 carries a 4-byte length and NMEA sentences (GPGGA, GPRMC), once a second. Command 18 starts it, 19
stops it. The dongle settings need `gps` and `GNSSCapability` (3) on. One implementation leaves the 4-byte length out, so this
has to be tried on a real dongle.

**Our app (`cpgps`).** It sends the DR position as GPGGA and GPRMC every second. Right after power-on the DR value is only where the car was
parked, so it starts once the receiver has had a position. When GPS is lost after that, as in a tunnel, it goes on with quality 6 (dead
reckoning); when the unit has been silent for 5 seconds, command 19 ends it. Android Auto gets nothing (the dongle is known to spoil the
time stamps there).

**The limit.** In the one published test we found, the position reached iOS but the phone preferred its own GPS. While the phone
has good reception there may be little to gain.

## Climate
**CarPlay can do it.** iOS 26 and later exchanges vehicle state through `vehicleStateProtocol`.
[carplay-ultra-lite](https://github.com/SafariForest/carplay-ultra-lite-gen5w) uses it by hooking the **CarPlay receiver built
into** Hyundai/Kia Gen5W units.
1. It adds the list of supported items to the receiver's info, and answers with `vehicleStateProtocol` in `enabledFeatures` when
   the phone offers it.
2. The phone opens a data channel encrypted with keys from the session.
3. Temperature, fan, A/C, recirculation, seat heating and so on are registered as numbered items and reported when they change.
   What is pressed on the phone comes back to the car.

**The stock dongle cannot.** It fails in two places.
- None of the messages from the unit to the dongle carries climate.
- The dongle runs the CarPlay session, and in a published capture with an iOS 26.5 phone it enabled only `viewAreas` although the
  phone offered `vehicleStateProtocol`.

The dongle firmware does have a function that tells the phone the outside temperature and a low-range warning (`VehicleStatus`),
reported to be switched on by the `DashboardInfo` setting. We found no way for the unit to feed it a temperature. Set
temperature, fan speed and A/C are not in it either.

**What is left**
- **cpview draws it over the CarPlay picture itself.** The most realistic way. phoenix puts the climate values into the shared
  memory `DatcRcvSharedMemory` (0x60 bytes, 8 slots of 12: u16 frame number, u8 length, data), and the stock climate screen
  (venus) reads them from there. What each byte means has not been worked out yet. Display only, no control.
- Changing the dongle firmware. The climate channel would have to be written from scratch, encryption included, and the dongle
  could be bricked.
- Turning the dongle into a [LIVI](https://github.com/f-io/LIVI) Link and running CarPlay on the unit. LIVI has climate, but all
  of it would have to be ported to WinCE, which is a very large job.

## Sources
- [lvalen91/CPC200-CCPA_resources](https://github.com/lvalen91/CPC200-CCPA_resources) (`e7635b8`): dongle firmware analysis,
  message tables, captures
- [lvalen91/carlink](https://github.com/lvalen91/carlink) (`4aaa491`): an implementation that sends GPS
- [f-io/LIVI](https://github.com/f-io/LIVI): where the climate feature comes from, and another way of sending GPS
- [SafariForest/carplay-ultra-lite-gen5w](https://github.com/SafariForest/carplay-ultra-lite-gen5w): climate from a built-in
  receiver
