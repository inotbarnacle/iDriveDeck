# iDriveDeck
if not using OBD with gauges, allow 5 seconds for fallback to initiate and gauges to load!!!

Vehicle gauges, tuning controls, diagnostics, and more under **My Vehicle** on BMW NBT Evo ID6 and EntryNav2.

Videos of the latest update can be found on Instagram at [@b58devkev](https://www.instagram.com/b58devkev/).

> **v0.8.0 has been withdrawn.** Some NBT Evo head units repeatedly restarted after installing the update. v0.8.1 excludes HUD-Deck and uses the standard CarPlayDeck integration. If you are affected by a startup loop, use the recovery-only utility for [macOS](https://github.com/inotbarnacle/iDriveDeck/releases/download/installer-v0.7.22/iDriveDeck-Recovery-macOS.zip) or [Windows](https://github.com/inotbarnacle/iDriveDeck/releases/download/installer-v0.7.22/iDriveDeck-Recovery-Windows.zip). It retries SSH during startup and moves HUD-Deck to a backup. A HUD fix is being tested.

[Download v0.8.1 for macOS or Windows](https://github.com/inotbarnacle/iDriveDeck/releases/tag/installer-v0.8.1) · [Installation guide](Installer.md) · [Change notes](CHANGELOG.md)

## NBT Evo ID6

Choose **NBT Evo** in the desktop installer. **Install full-screen apps** gives each app its own entry under **My Vehicle**. Open an entry to go directly to its full-screen dashboard. Turn the iDrive knob to highlight a control and press it to select.

Full-screen mode detects 800 × 480, 960 × 480, 1280 × 480, 1440 × 540 or 1920 × 720 and uses the matching layout. The bundle includes BoostDeck, ShiftDeck, WarmDeck, LaunchDeck, Engine Fault Codes, Road Jet, BEAMer and your choice of MHD+ Suite, Bootmod3 Suite, or MG Flasher. HybridDeck, xDrive Control, iDrive Appearance, SportDeck, and DPFDeck are optional.

Full-screen NBT Evo gauges use three data sources where available. Automatic diagnostic fallback uses Ethernet (HSFZ) and MOST. BMW Car Data Service supplies available RPM, road speed, oil and coolant temperatures, torque, acceleration and hybrid battery charge when diagnostics do not provide them. Supported readings depend on the app and vehicle.

### New NBT Evo apps and phone options

- **iDrive Appearance** controls snow and rain across iDrive menus and has separate 20-color palettes for the factory UI and iDriveDeck. Install it to change the shared app accent. Choose from Default, CarPlay Style, Frutiger and HUD Minimal themes. Its parent menu includes **Restart iDrive**.
- **SportDeck** displays vehicle performance data, including a G-force plot. Available readouts depend on the vehicle.
- **DPFDeck** displays particulate-filter readings and regeneration status on supported diesel engines.
- **CarPlayDeck** adds CarPlay navigation directions on compatible MOST and Ethernet clusters and head-up displays, plus optical MOST guidance on compatible EntryNav2 systems. NBT Evo uses the standard HUD-only integration. Enable directions from its menu after installation.

## EntryNav2

The same macOS and Windows installer now includes 12 native EntryNav2 menus. Choose **EntryNav2** and enter the head unit IP and its existing SSH password over wired ENET. The installer selects matching builds for W2408C1R, Q2051B1R and C1643D1R, with a reference fallback for unrecognized framework pairs. The native layouts under **My Vehicle** automatically fit the detected display. The 1280 × 480, 800 × 480 and 1440 × 540 layouts use the measured native app area and corresponding panel estimates.

The available apps include BoostDeck, ShiftDeck, WarmDeck, LaunchDeck, HybridDeck, Engine Fault Codes, Road Jet, BEAMer, MHD+ Suite, Bootmod3 Suite, MG Flasher, and xDrive Control. Vehicle data and tuning functions depend on the corresponding ECU and tune. EntryNav2 uses BMW Car Data Service for supported RPM, speed, coolant, oil temperature and hybrid charge readings when diagnostic data is unavailable.

## MINI F56

F56s came with several head units, and iDriveDeck runs on two of them: EntryNav2, and NBT Evo with ID5 or ID6. [MINI F56](source/docs/MINI-F56.md) shows how to tell them apart and includes a read-only check to run from a laptop. The source now also covers a manual gearbox and the automatic gearboxes in WarmDeck. On EntryNav2 it adds the F56's engines and a way to read the car without the ENET cable. The downloads get this with the next release. No owner has confirmed the readings on an F56 yet.

## Replacing older apps and future updates

The new installer backs up and removes the previous iDriveDeck or ID6Apps menus that it manages, then installs your selected set. Select every app you want to keep. Record the backup location and restart iDrive after installation.

Select **ID6 App Updates** in the desktop installer to expose **My Vehicle → ID6 App Updates**. After that, select a signed USB app pack from the release, copy its `ID6Apps.update` to a FAT32 drive, and choose **Install new apps** or **Update installed apps**. The ARM/QNX installation transaction was tested in an emulator. Physical USB insertion still needs vehicle validation.

[Build and release source](source/docs/RELEASE-BUILD.md) covers the standard NBT Evo apps, full-screen apps, and EntryNav2 ports.

## Features


- **BoostDeck** has nine configurable gauges. Open **OPTIONS → BoostDeck settings** to set pressure (psi, bar, or kPa), speed (mph or km/h), and temperature (°F or °C) independently, or switch between bars and circular dials. Picking a value returns to settings and shows the saved choice. **Configure gauges** and **Engine profile** are in the same menu. Gasoline and diesel keep separate gauge assignments.
- **BoostDeck alerts** use fresh vehicle readings while the dashboard is open. Set separate coolant and oil-temperature limits from 220–260 °F in 5 °F steps, or a low oil-pressure limit from 5–25 psi in 5 psi steps. The choices show in your selected units. Each starts off. Choose **Screen only** or **Screen + soft chime** under **Alert mode**. Units, dial style, thresholds, and alert mode survive an iDrive restart.
- **WarmDeck** shows engine oil, coolant, and transmission temperatures, with targets of 85, 75, and 40 °C. It estimates the warm-up time when current readings show a rising trend, and displays an advisory RPM guide while warming up. It reads only while open. The temperature targets are WarmDeck's display thresholds. [WarmDeck package](packages/warmdeck.zip)
- **LaunchDeck** times 0–60 and 60–130 mph or 0–100 and 100–200 km/h. The menu shows a green **Ready** check, **Measuring** during a run, and the last three results for each mode. Display resolution is 0.01 s, with measurement precision limited by OBD speed sampling. [LaunchDeck package](packages/launchdeck.zip)
- **ShiftDeck** displays live speed, an RPM bar, and shift lights with a selectable RPM threshold. Press **OPTIONS** to switch between mph and km/h. The readout updates in 10 RPM steps. The shift-light target is adjustable from 6,000 to 8,000 RPM in 100 RPM steps.
- **MHD+ Suite** offers four map slots and puts **Exhaust Flap** and **Max Cooling** under **Options**. The main screen shows the last map and Max Cooling settings accepted by the DME during the current app session.
- **HybridDeck** displays plug-in hybrid battery charge, health, power, voltage, current, and temperatures. [HybridDeck package](packages/hybriddeck.zip)
- **MG Flasher** offers map slots, burble slots, and Max Cooling. [MG Flasher package](packages/mgflasher.zip)
- **Bootmod3 Suite** is a control menu for compatible CustomROM tunes. It offers four map slots, exhaust flap control, Active Sound, and burble presets.
- **xDrive Control** temporarily selects rear-wheel drive on supported DSC versions. Mode changes require confirmed Park and zero speed. The F-series DSC_25 (0F1860) with LMV 0F1480 requires the engine running. The supported G-series DSCs require the engine off. See the [compatibility notes](source/docs/COMPATIBILITY.md#xdrive-control).
- **Engine Fault Codes** reads engine/DME fault codes and shows descriptions when available. After a confirmed clear, it rereads the fault memory and reports codes that remain. Park with ignition on and the engine off before confirming a clear.
- **Road Jet** uses throttle and steering to control the jet. It plays at up to 8 km/h (about 5 mph) and pauses when speed data is unavailable.
- **BEAMer** offers Front, Rear, Both, and Insane patterns on supported lighting modules. It checks for a valid speed of 8 km/h (about 5 mph) or less before each lighting step.

## iDrive menus

These screenshots were captured in an emulator. The highlight displays normally on the car's iDrive screen.

The snow images preview the app's snow effect over emulator captures.

### iDrive Appearance

<table>
  <tr>
    <td width="50%"><a href="images/v0.7.20/idrive-main-menu-green.png"><img src="images/v0.7.20/idrive-main-menu-green.png" alt="iDrive main menu in green" width="360"></a><br>iDrive main menu in green</td>
    <td width="50%"><a href="images/v0.7.20/idrive-main-menu-snow.png"><img src="images/v0.7.20/idrive-main-menu-snow.png" alt="Snow over the iDrive main menu" width="360"></a><br>Snow over the iDrive main menu</td>
  </tr>
  <tr>
    <td width="50%"><a href="images/v0.7.20/idrive-appearance.png"><img src="images/v0.7.20/idrive-appearance.png" alt="iDrive Appearance" width="360"></a><br>iDrive Appearance</td>
    <td width="50%"><a href="images/v0.7.20/idrive-appearance-snow.png"><img src="images/v0.7.20/idrive-appearance-snow.png" alt="Snow on in Appearance" width="360"></a><br>Snow on in Appearance</td>
  </tr>
  <tr>
    <td width="50%"><a href="images/v0.7.20/idrive-appearance-factory-ui.png"><img src="images/v0.7.20/idrive-appearance-factory-ui.png" alt="Factory UI palette" width="360"></a><br>Factory UI palette</td>
    <td width="50%"><a href="images/v0.7.20/idrive-appearance-app-ui.png"><img src="images/v0.7.20/idrive-appearance-app-ui.png" alt="iDriveDeck UI palette" width="360"></a><br>iDriveDeck UI palette</td>
  </tr>
</table>

### Apps

<table>
  <tr>
    <td width="50%"><a href="images/v0.7.20/boostdeck.png"><img src="images/v0.7.20/boostdeck.png" alt="BoostDeck" width="360"></a><br>BoostDeck</td>
    <td width="50%"><a href="images/v0.7.20/boostdeck-circular-gauges.png"><img src="images/v0.7.20/boostdeck-circular-gauges.png" alt="BoostDeck - Circular gauges" width="360"></a><br>BoostDeck - Circular gauges</td>
  </tr>
  <tr>
    <td width="50%"><a href="images/v0.7.20/shiftdeck.png"><img src="images/v0.7.20/shiftdeck.png" alt="ShiftDeck" width="360"></a><br>ShiftDeck</td>
    <td width="50%"><a href="images/v0.7.20/warmdeck.png"><img src="images/v0.7.20/warmdeck.png" alt="WarmDeck" width="360"></a><br>WarmDeck</td>
  </tr>
  <tr>
    <td width="50%"><a href="images/v0.7.20/launchdeck.png"><img src="images/v0.7.20/launchdeck.png" alt="LaunchDeck" width="360"></a><br>LaunchDeck</td>
    <td width="50%"><a href="images/v0.7.20/sportdeck.png"><img src="images/v0.7.20/sportdeck.png" alt="SportDeck" width="360"></a><br>SportDeck</td>
  </tr>
  <tr>
    <td width="50%"><a href="images/v0.7.20/hybriddeck.png"><img src="images/v0.7.20/hybriddeck.png" alt="HybridDeck" width="360"></a><br>HybridDeck</td>
    <td width="50%"><a href="images/v0.7.20/dpfdeck.png"><img src="images/v0.7.20/dpfdeck.png" alt="DPFDeck" width="360"></a><br>DPFDeck</td>
  </tr>
  <tr>
    <td width="50%"><a href="images/v0.7.20/engine-fault-codes.png"><img src="images/v0.7.20/engine-fault-codes.png" alt="Engine Fault Codes" width="360"></a><br>Engine Fault Codes</td>
    <td width="50%"><a href="images/v0.7.20/road-jet.png"><img src="images/v0.7.20/road-jet.png" alt="Road Jet" width="360"></a><br>Road Jet</td>
  </tr>
  <tr>
    <td width="50%"><a href="images/v0.7.20/beamer.png"><img src="images/v0.7.20/beamer.png" alt="BEAMer" width="360"></a><br>BEAMer</td>
    <td width="50%"><a href="images/v0.7.20/xdrive-control.png"><img src="images/v0.7.20/xdrive-control.png" alt="xDrive Control" width="360"></a><br>xDrive Control</td>
  </tr>
  <tr>
    <td width="50%"><a href="images/v0.7.20/mhd-suite.png"><img src="images/v0.7.20/mhd-suite.png" alt="MHD+ Suite" width="360"></a><br>MHD+ Suite</td>
    <td width="50%"><a href="images/v0.7.20/bootmod3-suite.png"><img src="images/v0.7.20/bootmod3-suite.png" alt="Bootmod3 Suite" width="360"></a><br>Bootmod3 Suite</td>
  </tr>
  <tr>
    <td width="50%"><a href="images/v0.7.20/mg-flasher.png"><img src="images/v0.7.20/mg-flasher.png" alt="MG Flasher" width="360"></a><br>MG Flasher</td>
    <td width="50%"><a href="images/v0.7.20/id6-app-updates.png"><img src="images/v0.7.20/id6-app-updates.png" alt="ID6 App Updates" width="360"></a><br>ID6 App Updates</td>
  </tr>
</table>

## License

The [iDriveDeck license](LICENSE.md) reserves reuse and redistribution rights
for new original project code. Previously licensed code and third-party
components retain their existing license terms.

## Credits

- [st1ng — CarPlay Advanced](https://github.com/st1ng/nbtevo-carplay-advanced). CarPlayDeck includes this project in the iDriveDeck installer for ease of installation for community members.
- [ronpyvn — NBT Evo HUD Sport](https://github.com/ronpyvn/nbtevo-hud-sport) for the HUD work used in HUD-Deck.
- I expanded HUD-Deck's red light and speed camera alerts and added the country database using worldwide OpenStreetMap data from [Speedcams.world](https://speedcams.world), together with official camera data. See [camera data and attribution](source/hud-deck/CAMERA-DATA.md).
