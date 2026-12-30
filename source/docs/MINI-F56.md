# MINI F56

iDriveDeck can run on a MINI F56 that has a supported head unit. The head unit decides this, not the engine. The apps know the F56's engines and gearboxes, including the manual one, but no F56 owner has confirmed the readings yet. The [car check](#check-the-car-from-a-laptop) shows within a minute what a particular car answers.

The v0.8.1 downloads have only part of this: BoostDeck on NBT Evo reads the engine and the automatic gearboxes. The rest is in the source and comes with the next release: support for the manual gearbox, WarmDeck's gearbox reading, and on EntryNav2 BoostDeck's engine and gearbox readings and a [second way to reach the car](#on-entrynav2).

With v0.8.1 on NBT Evo and a manual gearbox, BoostDeck pauses for up to a second at a time, because it waits for a gearbox that isn't there. To avoid that, open **Settings → Configure gauges** in BoostDeck and change **Gauge 5** from **Trans temp** to another reading, such as **Oil temp**.

## Which head unit is it?

F56s were built with several head units. On a car with factory navigation, the name of the map tells which one. Open **Navigation**, press **OPTION** and scroll down to **Navigation system version**.

| Map name | Option code | Built | Head unit | iDriveDeck |
| --- | --- | --- | --- | --- |
| Road Map … **Route** | 6UM | Until early 2017 | EntryNav, the first generation | No |
| Road Map … **Way** | 6UM, later 609 or 6NP | From March 2017 | EntryNav2 | Yes. Choose **EntryNav2** in the installer |
| Road Map … **Next** | 609 | Until about June 2016 | Original NBT, software `NBT_…` | No. See [Head units that need a port](#head-units-that-need-a-port) |
| Road Map … **Evo** | 609 | From about July 2016 | NBT Evo, software `NBTevo_…` | Yes with ID5 or ID6. An NBT Evo that still runs ID4 needs an update to ID5 or ID6 first |

The option code is in the car's equipment list, which a dealer or a VIN decoder can show. Together with the build month, it shows which head unit the car most likely left the factory with. Cars with 6FP, the radio without navigation, have the same head units as those with 6UM.

The [car check](#check-the-car-from-a-laptop) names the head unit in any F56, with or without factory navigation. Over SSH, the installer's **Check compatibility** does that too, and changes nothing.

Swapping the head unit or updating ID4 to ID5 or ID6 is work for a coding specialist and falls outside this project.

The map names and option codes are in [MINI's bulletin SI M65 10 15](https://static.nhtsa.gov/odi/tsbs/2021/MC-10204665-9999.pdf). [SI M84 07 18](https://static.nhtsa.gov/odi/tsbs/2018/MC-10145375-9999.pdf) lists EntryNav2 in cars with 6UM or 6FP from March 1, 2017. MINI's bulletins give no date for the first NBT Evo in an F56. July 2016 is what an [accessory maker](https://pdf.ampire.de/ampire/LDS-Kompa-mini.pdf) uses. Owners report F56s with EntryNav2 from 2019 and 2022 in [EntryNav2-Android-Auto](https://github.com/Jiraiya43/EntryNav2-Android-Auto/blob/main/docs/COMPATIBILITY.md), and F56s with an original NBT in [nbt-aacp](https://github.com/valinet/nbt-aacp).

### On EntryNav2

The menus are built for the head unit software W2408C1R, Q2051B1R and C1643D1R. A Cooper SE F56 from 2022 [has W2408C1R](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/431). For any other version the installer offers its reference menus, which haven't been checked against that version.

The v0.8.1 menus read the car over Ethernet only, through its diagnostic gateway. In a MINI that isn't enough. BoostDeck [got no readings that way](https://github.com/zerionz/iDriveDeck/pull/2) in an F57 with EntryNav2. In an F56 JCW, the head unit [can't rely on it without the ENET cable](https://github.com/cerary/MINI-EntryNav2-JCW-Gauge/pull/1). In an [X1 F48](https://github.com/inotbarnacle/iDriveDeck/pull/364), a close relative, it found no gateway with the cable plugged in.

Both MINIs do answer over MOST, the network between the head unit and the rest of the car. [MINIStats](https://github.com/cerary/MINI-EntryNav2-MINIStats) reads the engine and the gearbox of that F56 this way. In the source, BoostDeck, ShiftDeck, WarmDeck, LaunchDeck and Engine Fault Codes now do the same [when the gateway gives nothing](MOST.md#entrynav2). The first readings then take a few seconds longer. After an installation, the installer says which of the two ways answered. So far this has only run against a simulated car.

The tuning menus, HybridDeck, Road Jet, BEAMer and xDrive Control still need the gateway. If the installation didn't find it, BoostDeck, ShiftDeck and Engine Fault Codes search for it themselves and save its address for the other menus.

## Check the car from a laptop

This needs an ENET cable, Python 3 and this source folder, but no SSH. Park the car, switch on the ignition and close other diagnostic apps. With the engine idling, the values are easier to judge.

```sh
python3 tools/check_car.py --out my-car.json
```

On Windows, use `py -3 tools\check_car.py --out my-car.json`. The check finds the car by itself. It only sends read requests, about 40 of them, and stops if the car is moving. This is what it shows for a simulated F56 with a three-cylinder engine and a manual gearbox:

```text
Engine     DME_BX8 (0F1D20), listed for the F56
Gearbox    no gearbox computer. That is normal with a manual
Brakes     DSC_I1 (0F1C50), listed for the F56
Head unit  NBT Evo with ID5 or ID6. The installer supports it

Reading                   BMW request                 Standard request
Ignition timing           9 deg [22 59FA]             9 deg [01 0E]
Intake air                34.5 C [22 580F]            34 C [01 0F]
Coolant                   -                           90 C [01 05]
…
BoostDeck: 6 of 7 readings available, without oil pressure. Boost is 8.7 psi
WarmDeck: all readings available
…
```

Where both columns have a value, they should agree.

The check recognizes the head unit from its list of parts. It knows NBT Evo and EntryNav2 by their software. The first EntryNav and the original NBT show by their hardware number, which MINI lists in [bulletin SIM 65 02 19](https://static.nhtsa.gov/odi/tsbs/2019/MC-10165273-9999.pdf). A first EntryNav [in a BMW 318i](https://github.com/ulascansenturk/entrynav1-recon) answered this request with one of those numbers.

The JSON file holds every request with its reply. It contains no VIN and leaves out the workshop details that a head unit stores. It is the most useful thing to attach to a report about an F56.

## Readings

BoostDeck identifies the engine with `22 F150` and uses the row for that engine in [dme_signal_table.h](../native/src/common/dme_signal_table.h). `01` requests are standard OBD readings.

| Reading | `DME_BX8` (`0F1D20`, `0F1D22`) | `DME8FF_R` (`0F25A0`, `0F25A2`) |
| --- | --- | --- |
| Boost | `01 0B` minus `01 33` | `22 4205` minus `22 4201` |
| AFR | `22 5889` | `22 5889` |
| Ignition timing | `22 59FA` | `22 4A49` |
| Intake air | `22 580F` | `22 580F` |
| Rail pressure | `01 23` | `22 56D7` |
| Oil pressure | None known, stays blank | `22 586F` |
| Coolant | `01 05` | `22 4300` |
| Oil temperature | `01 5C` | `01 5C` |

A 2016 Cooper with the 1.5-litre three-cylinder engine most likely has `DME_BX8`. The X1 F48 above, with a two-litre engine, answered `0F25A2`, and `0F23A0` for its automatic gearbox. If the engine refuses a `22` request from this table, BoostDeck uses the standard one for that reading instead. Oil pressure has none.

| Gearbox | Identification | Temperature |
| --- | --- | --- |
| Automatic | `GSAW01` `0F1C80`, `GSAW02FH` `0F23A0`, `GSAW02FP` `0F23A8` | `22 403D`, one byte minus 40 °C |
| Seven-speed dual clutch | `GSGE01QT` `0F2380`, `GSGE01QW` `0F2388` | `22 40A0`, two signed bytes ÷ 4 °C |
| Manual | No reply | None |

If a gearbox gives nothing for its own request three times in a row, the apps use `22 DA12` instead, which reads the gearbox on other models.

A manual car has no gearbox computer, and waiting for one used to hold up the other gauges. After three unanswered requests, BoostDeck and WarmDeck now ask less and less often, down to once a minute. WarmDeck then needs only oil and coolant for its warm-up estimate, and its transmission tile shows a dash.

Road Jet needs the accelerator pedal, `22 480B` or `01 5A`. It also uses the steering angle, `22 DB57` from the power steering. If an F56 doesn't give that one, the game still plays with the pedal only. ShiftDeck, LaunchDeck and Engine Fault Codes use standard requests.

xDrive Control has nothing to switch on an F56, which is front-wheel drive. The tuning menus need a tune from their own maker, whichever head unit the car has.

### Candidates

The [OBDb project](https://github.com/OBDb/MINI-Hardtop) lists more requests for this car, such as `22 4436` for absolute oil pressure and `22 4650` for the gearbox temperature from the engine computer. The car check tries them and shows them separately. No app uses them for `DME_BX8` until someone has compared them with a trusted readout, as described in [Port BoostDeck to another car](PORTING.md).

## The round screen

A MINI's round frame covers both sides of the screen. EntryNav2-Android-Auto keeps its controls 40 pixels from each side of a 1280-pixel-wide screen, and owners of an F54 and an F56 saw them clear of the frame. Its 25 pixels for an 800-pixel-wide screen are not confirmed.

The full-screen pages fit. In every theme, their readings and texts stay between 48 and 1231 pixels at 1280 × 480, and at least 30 pixels from the edge at 800 × 480. Only the coloured bar beside the page title and the left edge of the two buttons in ID6 App Updates reach into those margins. A host test guards this. The native EntryNav2 pages stay clear as well if the app area is centred, which hasn't been checked on a car.

## Head units that need a port

The original NBT and ID4 on an NBT Evo use older versions of the same plugin framework. iDriveDeck's plugins are built for ID5 and ID6, so the installer refuses these units. A port starts with evidence from a real unit. This reads the framework libraries, their folder and the firmware version, and changes nothing:

```sh
python3 tools/capture_headunit.py --head HEAD_IP --firmware NBT_O16255A --legacy --include-frameworks --out PRIVATE_NEW_DIR
```

Use the code shown in iDrive. The [Trio Collector](../tools/trio-collector/Quick%20Start.md) collects the same facts without the libraries themselves. Keep the libraries private: they are BMW's. The next steps are the comparison and build in [New firmware](BUILD.md#new-firmware), which need the licensed QNX toolchain, and a parked test on that head unit.

The first-generation EntryNav is a different system, and nothing here applies to it. People who study it [know no safe way yet](https://github.com/SimonRenggli1/entrynav1-carplay) to run software on it.

## Still to confirm on a car

- Which engine and gearbox identification an F56 returns, and whether the readings above match a trusted readout at two temperatures.
- That a manual car leaves gearbox requests unanswered.
- How far the round frame reaches on an 800-pixel-wide screen and over the native EntryNav2 pages.
- The layout of the head unit's software part list (`22 F101`), and the identification number of each head unit.
- That the EntryNav2 menus read an F56 over MOST, as other projects do, and how often the readings refresh.
- Whether the light module supports BEAMer. The car check reports what it answers. The one in the X1 F48, `0F19C0`, isn't supported.
