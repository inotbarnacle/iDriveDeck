# iDriveDeck Desktop Installer v0.8.1

[Download the installer](https://github.com/inotbarnacle/iDriveDeck/releases/tag/installer-v0.8.1). The macOS app supports Apple silicon and Intel Macs. On Windows, open the x64 folder for Intel or AMD PCs, or the ARM64 folder for Windows on ARM.

## Enable temporary SSH first

1. Park the car, wake iDrive, and connect the computer to the car with a wired ENET adapter.
2. Download the [Bavarian SSH Client](https://ssh.bavarian-aa.uk/) for your computer. Open it and choose **Enable SSH**. Leave the SSH IP field blank for automatic discovery unless you already know the head unit address.
3. Wait for the client to report that SSH is enabled. Keep iDrive awake and the network connected. Temporary SSH ends when the head unit reboots.

## Check compatibility and install

1. Unzip the download and open **ID6Apps Installer**. It opens a page in your browser on the local computer.
2. Choose the adapter. Leave the head unit IP blank for automatic discovery. Enter the IP in **Connection settings** if you know it or discovery fails. The installer uses the default SSH password.
3. Select each menu you want, including any combination of tuning suites. Use Select all or Clear all to edit the entire selection. ID6 App Updates and CarPlayDeck are also optional. WarmDeck shows engine oil, coolant, and transmission warm-up progress. xDrive Control depends on the DSC controller.
4. Choose **Check compatibility**. Verify the SSH fingerprint for your head unit when prompted. For NBT Evo, the check reports the firmware profile status, display size, and diagnostic gateway. See the [compatibility matrix](https://github.com/inotbarnacle/ID6_apps_prerelease/blob/main/source/docs/COMPATIBILITY.md) for the evidence behind each profile.
5. Choose **Install selected menus**. Wait for verification and record the backup path. Restart iDrive while parked, then open the menus under **My Vehicle**.

## Uninstall

1. Before removing an app, set the vehicle controls to the state you want to keep.
   To remove iDrive Appearance, choose **Factory accent** in the app first if
   you want to restore the stock color. Re-enable temporary SSH if iDrive has rebooted.
2. Open the installer, change **Operation** to **Uninstall full-screen apps** (NBT Evo) or **Uninstall menus** (EntryNav2), and select only the menus you want to remove. Choose **Uninstall selected menus**.
3. Record the backup path shown by the installer. Restart iDrive while parked and check **My Vehicle**. Follow the [restore directions](https://github.com/inotbarnacle/ID6_apps_prerelease/blob/main/AgentReadMe.md#uninstall) to move the original folder back if needed.

## Head unit choices

Not sure which head unit the car has? With factory navigation, open **Navigation → OPTION → Navigation system version** in iDrive and look at the name of the map. **Way** means EntryNav2. **Evo** means NBT Evo, which needs ID5 or ID6. The older EntryNav (**Route**) and the original NBT (**Next**) can't run iDriveDeck. A MINI F56 can have any of these. See [MINI F56](https://github.com/inotbarnacle/iDriveDeck/blob/main/source/docs/MINI-F56.md).

Select **NBT Evo** and **Install full-screen
apps** to install the independent dashboards together. The full-screen
installer reads the active iDrive layer or display. It fits the RHMI controls and artwork to that aspect ratio and passes the measured pixel dimensions to the full-screen renderer. Automatic uses the compact layout if the head unit reports no usable display dimensions.
Firmware without a verified runtime profile can also be installed. Installing backs up
the previous ID6Apps menu set and retires managed dashboards outside the new
selection.
Each full-screen tuning suite and vehicle tool can be independently selected. Select iDrive Appearance
to change any iDriveDeck app color. Factory and app accents have separate controls. SportDeck and DPFDeck are optional full-screen NBT Evo apps.
Full-screen ShiftDeck has a 6,000–8,000 RPM
target picker and a **Speed units** toggle under OPTIONS. The RPM number
updates in 10 RPM steps. Standalone NBT Evo
ShiftDeck has the same RPM range under OPTIONS. Turn the iDrive knob to move
the full-screen highlight and press it to activate the selected control.

On NBT Evo, the optional **DCT temperature** setting is in BoostDeck Settings
and in WarmDeck under OPTIONS. It switches the transmission-temperature source
for both apps and is off by default. The DCT source includes the GS7D36SG
status block recorded on an F82 M4.
If the transmission does not return a usable value, the temperature stays blank.
Use **OPTIONS → Temperature units** in WarmDeck to switch between Celsius and Fahrenheit.

Select **EntryNav2** for native menus. Automatic reads the display mode from the framebuffer or DRM and centres the app artwork within the available native state. A manual override is available. Connect over wired ENET and supply the
head unit IP and existing SSH password. The
installer prefers an exact framework match and offers the reference
builds for other firmware. Each archive still checks platform, storage,
connector conflicts, and loader dependencies before installing. Previous
managed menus are backed up before replacement. Afterwards the installer says
how the menus can reach the car: through its diagnostic gateway, over MOST or both.

The W2408C1R, Q2051B1R and C1643D1R test builds passed ARM QEMU plugin-loader
checks. Confirm menu loading and vehicle functions while parked.

## BEAMer and Road Jet

BEAMer uses a speed cutoff of 8 km/h (about 5 mph). Road Jet only needs
accelerator input and optionally reads steering.
On NBT Evo, BEAMer tries the MOST diagnostic tunnel if ENET is unavailable.
The head unit still needs access to the lighting controller and a vehicle
speed reading. The installer reports a missing gateway separately from
the SSH and display checks.


## iDrive Appearance

Open **My Vehicle → iDrive Appearance** for snow, rain and two independent
accent pages. **Factory UI** changes the supported BMW theme. **iDriveDeck UI**
changes the accent bar on native iDriveDeck screens and the highlights in
full-screen apps. Each palette shows 20 color tiles. Select iDrive Appearance under **Install full-screen apps** for its full-screen layout. The Appearance menu has both reset options and **Restart iDrive**, which uses the factory ON/OFF app reset command. Under App themes choose Default, CarPlay Style (18 selectable wallpapers and frosted glass), Frutiger, or HUD Minimal. BoostDeck bars
and dials follow the iDriveDeck UI accent. Snow and rain stay on when you
return to My Vehicle or the BMW main menu. Select the active effect again to
turn it off.

## CarPlayDeck

Select CarPlayDeck on its own or alongside the vehicle menus. The package is included in the desktop installer.

| Head unit | Features |
| --- | --- |
| NBT Evo (iDrive 6) | CarPlay navigation in a compatible HUD and cluster. Opens under Media/Radio. Automatic MOST or Ethernet cluster detection. Includes HUD effects, iDrive controls and the factory ON/OFF app reset. Enable directions in CarPlayDeck after the first successful iDrive startup. |
| EntryNav2 | Native optical MOST HUD guidance, lane rendering, layout, color, and preview controls for the supported Linux CarPlay service layout. Opens in smartphone apps. |

Working CarPlay and compatible vehicle display hardware are required. The installer selects firmware-dependent features automatically. EntryNav2 support is based on an optical MOST HUD equipped MINI; other vehicles need in-car validation.

## Recovery from v0.8.0

HUD-Deck is excluded from v0.8.1 and is removed during a full-menu replacement install if present. If iDrive is caught in a startup loop, use **Recover v0.8.0 bootloop** in the installer over wired ENET, or the standalone recovery utility from the v0.7.22 release, to move HUD-Deck to a backup.
