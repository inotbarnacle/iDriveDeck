# Change notes

## Unreleased

- BoostDeck and WarmDeck no longer stall on a car with a manual gearbox. WarmDeck then estimates the warm-up from oil and coolant alone.
- WarmDeck identifies the gearbox and reads its own temperature, as BoostDeck already did on NBT Evo. If a gearbox keeps refusing that request, both apps use the previous one.
- EntryNav2: BoostDeck identifies the engine and gearbox, and uses standard OBD readings where the engine has no known BMW one. Oil pressure has no standard reading, so it stays blank on such an engine.
- EntryNav2: BoostDeck, ShiftDeck and Engine Fault Codes search for the diagnostic gateway themselves if the installation didn't find it. Before, they stayed blank.
- EntryNav2: BoostDeck, ShiftDeck, WarmDeck, LaunchDeck and Engine Fault Codes read the car over [MOST](source/docs/MOST.md#entrynav2) when the gateway gives nothing, as in a MINI without the ENET cable. The installer says which of the two ways answered. This hasn't run on a car yet.
- Adds a [MINI F56 guide](source/docs/MINI-F56.md) with the head units that work, the readings and what is still unconfirmed. No owner has confirmed the readings on an F56 yet.
- The installer names an original NBT, an NBT Evo without ID5 or ID6, or a head unit of the other type, instead of reporting a connection problem.
- Adds `tools/check_car.py`, which shows from a laptop which head unit a parked car has and what its computers answer. It only reads.
- The capture utility and the Trio Collector also accept an NBT Evo with ID4 and an original NBT, as evidence for a port.

## v0.8.1

- Restores the v0.8.0 themes and individually selectable menus while withdrawing HUD-Deck.
- Replacing installed menus retires HUD-Deck from the withdrawn release.
- CarPlayDeck uses the standard NBT Evo HUD-only integration and restores startup recovery for interrupted starts. Directions are enabled from the menu after installation.
- Fixes the EntryNav2 CarPlay bridge dependency on older glibc systems.
- Includes the recovery operation for affected NBT Evo head units.

## v0.8.0

- Adds individually selectable menus and optional App Updates and CarPlayDeck.
- Adds Default, CarPlay Style, Frutiger and HUD Minimal themes, with selectable CarPlay Style backgrounds.
- Uses the factory OnOff application reset for iDrive Appearance and CarPlayDeck.
- Adds full-screen HUD-Deck with Tach1, a configurable shift light, rev range, and red light and speed camera alerts with 124 selectable countries.
- Updates HUD-Deck controller navigation and keeps a single HUD renderer active.
- Expands CarPlayDeck support for compatible MOST and Ethernet clusters, HUDs, and optical EntryNav2 HUDs.

## v0.7.22

- Adds BMW Car Data Service as a third telemetry source for the full-screen NBT Evo gauges alongside Ethernet diagnostics and automatic MOST fallback.
- BoostDeck, WarmDeck, ShiftDeck, LaunchDeck, SportDeck and HybridDeck can show supported iDrive-published readings when diagnostics are unavailable.
- Adds xDrive status readback for DSC_10 paired with LMV 0F1480.

## v0.7.21

- NBT Evo installs use the full-screen apps by default.
- EntryNav2 artwork fits the native display area using the detected screen resolution.
- EntryNav2 dashboard gauges can use BMW Car Data Service when diagnostic values are missing.
- The NBT Evo App Updates menu can add full-screen menus from a matching signed USB package after the initial desktop installation.
- Automatic diagnostics retry MOST after Ethernet failures.
- Retains CarPlayDeck for factory CarPlay navigation in HUD.

## v0.7.20

- BEAMer and Road Jet use a speed cutoff of 8 km/h (about 5 mph). Either app pauses or stops if speed exceeds the cutoff or the reading is lost.
- Bootmod3 and the standalone exhaust flap worker use their respective captured S55 fallback requests after a matching format rejection.
- WarmDeck counts the time spent waiting for a diagnostic reply against sample freshness.
- MOST diagnostics keep the DSI client alive until an in-progress stop call returns.

## v0.7.20

- Adds iDrive Appearance with snow, rain, separate factory and app palettes, and a restart control.
- Adds SportDeck and DPFDeck as optional NBT Evo apps.
- Adds CarPlayDeck for factory CarPlay navigation in HUD.
- Refreshes full-screen layouts and EntryNav2 support.

## v0.7.19

- Recovers from empty managed plugin folders left behind after a reset.
- Adds an 800 × 480 EntryNav2 layout for 6.5-inch displays.
- Adds the captured GS7D36SG transmission temperature source to BoostDeck and WarmDeck.
- Fixes LaunchDeck record reads after I/O errors and BoostDeck telemetry parsing across numeric locales.
- Accepts explicitly addressed, on-link EntryNav2 and NBT Evo SSH peers at the edge of the ENET subnet. Updates the Trio Collector to accept explicitly addressed private on-link subnets.
- Publishes the standard, full-screen and EntryNav2 source together.

## v0.7.18

- Renames the project to **iDriveDeck**.
- Adds 12 native EntryNav2 menus to the desktop installer under **EntryNav2**.
- Adds independent full-screen NBT Evo ID6 apps under **My Vehicle**, with layouts for five panel sizes from 800 × 480 to 1920 × 720.
- Gives MHD+ Suite, Bootmod3 Suite, and MG Flasher a shared full-screen design with their own logos and controls.
- Displays ShiftDeck RPM in 10 RPM steps and adds shift-light targets from 6,000 to 8,000 RPM.
- Backs up and replaces previously installed managed menus. Retires HUD Gauges from the installer.
- Adds **ID6 App Updates** to the full-screen bundle for future signed USB updates.

## v0.7.6

- Adds MG Flasher live controls and HybridDeck for plug-in hybrid telemetry, including battery health where reported.
- BoostDeck gets larger circular gauges, radio-button settings, gasoline rail-pressure fallback, and improved handling of unavailable signals and an occupied HUD sharing port.
- Bootmod3 detects supported ROMs automatically. Exhaust flap and Active Sound work independently of the ROM lookup.
- The installer qualifies firmware variants by two matching framework hashes and reads firmware from Jacinto first on split-node head units.
- Engine Fault Codes gains a wider code column and a read-only diagnostic trace.

- **v0.7.5** adds T24081I as an exact-hash alias of Y24073J. The Windows and macOS installers offer opt-in [CarPlay Advanced HUD by @st1ng](https://github.com/st1ng/nbtevo-carplay-advanced).

- **v0.7.5-rc9** labels the ethanol gauge tile `E%`.

- **v0.7.5-rc8** shortens BoostDeck tile captions to fit the bars and dials, with abbreviated captions for the narrow gauge.

- **v0.7.5-rc7** LaunchDeck uses a dedicated telemetry port so its menu can coexist with BoostDeck.

- **v0.7.5-rc6** adopts the standalone QNX worker and RHMI plugin layout from [Andreas Boehm’s PR #109](https://github.com/inotbarnacle/ID6_apps_prerelease/pull/109).

- **v0.7.5-rc5** uses the measured engine-running Park response for DSC_25 with LMV 0F1480. [zelnkup’s PR #114](https://github.com/inotbarnacle/ID6_apps_prerelease/pull/114)

- **v0.7.5-rc4** narrows the BoostDeck low-oil-pressure alert choices to 5–25 psi. Earlier saved thresholds above 25 psi load as 25 psi.

- **v0.7.5-rc3** adds WarmDeck to the native packages and desktop installer. It shows warm-up progress for engine oil, coolant, and transmission fluid from existing read-only diagnostics.
- **xDrive documentation** records FreZZZeR's factory SGBD cross-check and zelnkup's follow-up drive observations for DSC_25.

- **v0.7.5-rc2 BoostDeck** adds saved unit combinations, circular dials, and configurable coolant, oil temperature, and low oil pressure alerts with a soft chime option. Choice lists close after selection and show the saved value on the settings page. The compact dial artwork follows [lucasaviao’s image-size findings](https://github.com/inotbarnacle/ID6_apps_prerelease/issues/55#issuecomment-6975682884).
- **Engine Fault Codes** waits for a clear response, verifies fault memory in the active session, and reports when the ECU acknowledges the clear but codes remain. A possibly delivered clear is not retransmitted.

- **Desktop installer v0.7.5-rc1** reuses one logical layout on 8:3 displays and stages compact layouts on narrower panels, based on Andreas Boehm’s measurements. It adds W20204I and recognises the submitted J16383I and O18184I capture-only profiles.
- **HUD Gauges** starts on demand per iDrive session, shares dashboard telemetry, and yields to native projection add-ons and dashboards using the MOST diagnostic tunnel. Its reference HUD handles still require compatible cluster hardware.

- **Engine Fault Codes and MHD+ Suite** wait up to three seconds for another app to release diagnostics. MHD+ sends the requested map command once after acquiring the gateway.
- **HUD Gauges** polls after a 30 ms gap between reads and checks for redraws every 5 ms.
- **Desktop installers v0.7.4 beta** add exact framework matches for M17345I, R19101I, S19221I, and T23235J.

- **BoostDeck** has nine configurable gauge positions in the original layout and separate saved gasoline and diesel layouts. New choices include OBD oil temperature, control module voltage, RPM, load, air flow, and fuel rate.
- **LaunchDeck** adds 0–60 and 60–130 mph plus 0–100 and 100–200 km/h timing with three saved results per mode.
- **MHD+ Suite** shows the last map and Max Cooling settings acknowledged by the DME.
- **xDrive Control** incorporates the DSC_25/LMV 0F1480 profile with engine-running, Park, and zero-speed checks.
- **Diagnostic gateway** lookup supports a shared address and link-local HSFZ discovery. Bootmod3 and HUD Gauges report more specific compatibility failures.

- **Desktop installers v0.7.3 beta** add eleven firmware and framework profiles and manual firmware and display selection when automatic detection cannot read them.
- **BoostDeck** saves color and units across iDrive restarts. **ShiftDeck** saves units and shift-light RPM.

- **MOST fallback** covers Bootmod3 map switching, Exhaust Flap and Active Sound, plus the dedicated Exhaust Flap submenu in MHD+ Suite. Bootmod3 burble presets and xDrive still require HSFZ.
- **Desktop installers v0.7.1 beta** embed both rebuilt workers.

- **BoostDeck** has faster gauge updates, a new layout, an Active Ethanol gauge, and metric measurements under OPTIONS.
- **ShiftDeck** performance improvements.
- **MHD+ Suite** groups map switching, exhaust flap control, and Max Cooling. The new Max Cooling tiles show the last request accepted by the DME.
- **Bootmod3 Suite** adds a new control menu for compatible CustomROM tunes. Beta.
- **xDrive Control** adds an xDelete-style menu for temporary rear-wheel drive on supported DSC variants.
- **Engine Fault Codes** reads engine codes and shows their descriptions when available. It can read codes even when the DME refuses to clear them.
- **HUD Gauges** adds a curved windshield tachometer and numeric boost in PSI, with a persistent on/off checkbox. The packaged build targets the reference 340i with its factory HUD.
- **Dashboard diagnostics** uses the MOST fallback from PR #9 in the packaged workers. A per-app gateway address can be set in gateway-ip.txt.
- **Exhaust Flap** moves under MHD+ Suite → Options, alongside Max Cooling.
- **Desktop installers** add a read-only compatibility check and recognize matching N18092I and P18362I framework captures.
- **xDrive Control** distinguishes missing DSC replies, negative replies, and detected DSC indices outside the write allowlist.
