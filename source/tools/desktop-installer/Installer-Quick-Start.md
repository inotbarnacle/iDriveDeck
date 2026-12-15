# iDriveDeck Desktop Installer v0.7.20-test.12

The macOS app supports Apple silicon and Intel Macs. On Windows, open the `x64` folder for Intel or AMD PCs, or the `arm64` folder for Windows on ARM. On Linux, extract the `.tar.gz` archive and run `x64/ID6AppsInstaller` (Intel/AMD) or `arm64/ID6AppsInstaller` (ARM64).

## Enable temporary SSH first

1. Park the car, wake iDrive, and connect the computer to the car with a wired ENET adapter. On Linux, configure the wired Ethernet connection's IPv4 method as **Link-Local Only** (`169.254.x.x`) so automatic ENET discovery can reach the car (for example with NetworkManager: `nmcli connection add type ethernet ifname <eth-iface> con-name BMW-ENET ipv4.method link-local ipv4.never-default yes ipv6.method disabled`, then `nmcli connection up BMW-ENET`). Setting `ipv4.never-default yes` keeps Wi-Fi or a phone hotspot active for internet access. Ensure your firewall permits UDP replies on the ENET interface.
2. Download the [Bavarian SSH Client](https://ssh.bavarian-aa.uk/) for your computer. Open it and choose **Enable SSH**. Leave the SSH IP field blank for automatic discovery unless you already know the head unit address.
3. Wait for the client to report that SSH is enabled. Keep iDrive awake and the network connected. Temporary SSH ends when the head unit reboots.

## Check compatibility and install

1. Extract the download and open **ID6Apps Installer** (on Linux, run `./x64/ID6AppsInstaller` or `./arm64/ID6AppsInstaller`). It opens a page in your browser on the local computer and prints the local URL to stdout (pass `-no-browser` if you prefer to open the URL manually).
2. Choose the adapter. Leave the head unit IP blank for automatic discovery. Enter the IP in **Connection settings** if you know it or discovery fails. The installer uses the default SSH password.
3. Select the menus you want. Choose MHD+ Suite, Bootmod3 Suite, MG Flasher, or no tuning suite. WarmDeck shows engine oil, coolant, and transmission warm-up progress. xDrive Control is experimental and depends on the DSC controller.
4. Choose **Check compatibility**. Verify the SSH fingerprint for your head unit when prompted. For NBT Evo, the check reports the firmware profile status, display size, and diagnostic gateway. See the [compatibility matrix](https://github.com/inotbarnacle/ID6_apps_prerelease/blob/main/source/docs/COMPATIBILITY.md) for the evidence behind each profile.
5. Choose **Install selected menus**. Wait for verification and record the backup path. Restart iDrive while parked, then open the menus under **My Vehicle**.

## Uninstall

1. Before removing an app, set the vehicle controls to the state you want to keep.
   To remove iDrive Appearance, choose **Factory accent** in the app first if
   you want to restore the stock color. Re-enable temporary SSH if iDrive has rebooted.
2. Open the installer, change **Operation** to **Uninstall**, and select only the menus you want to remove. Choose **Uninstall selected menus**.
3. Record the backup path shown by the installer. Restart iDrive while parked and check **My Vehicle**. Follow the [restore directions](https://github.com/inotbarnacle/ID6_apps_prerelease/blob/main/AgentReadMe.md#uninstall) to move the original folder back if needed.

## Head unit choices

Select **NBT Evo** for the standard menus or choose **Install full-screen
apps** to install the independent dashboards together. The full-screen
installer reads the active iDrive layer or display. It fits the RHMI controls and artwork to that aspect ratio and passes the measured pixel dimensions to the full-screen renderer. Automatic uses the compact layout if the head unit reports no usable display dimensions.
Unverified NBT Evo firmware is available as early beta. Installing backs up
the previous ID6Apps menu set and retires managed dashboards outside the new
selection.
The full-screen installer can
also install full-screen Bootmod3 Suite or MG Flasher instead of MHD+ Suite,
and can add full-screen xDrive Control or HybridDeck. Select iDrive Appearance
to change any iDriveDeck app color. Factory and app accents have separate controls. SportDeck and DPFDeck are optional native menus in either mode.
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

Select **EntryNav2 (early beta)** for native menus. Automatic reads the framebuffer and fits the layout to its aspect ratio. A manual override is available. Connect over wired ENET and supply the
head unit IP and existing SSH password. The
installer prefers an exact framework match and offers the reference beta
builds for other firmware. Each archive still checks platform, storage,
connector conflicts, and loader dependencies before installing. Previous
managed menus are backed up before replacement.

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
full-screen apps. Each palette shows 20 color tiles. Select iDrive Appearance under **Install full-screen apps** for its full-screen layout. The Appearance menu has both reset options and **Restart iDrive**. BoostDeck bars
and dials follow the iDriveDeck UI accent. Snow and rain stay on when you
return to My Vehicle or the BMW main menu. Select the active effect again to
turn it off.

## Phone projection

Choose the head unit, then **Phone projection**.

| Head unit | Option | What to expect |
| --- | --- | --- |
| NBT Evo (iDrive 6) | Wired Android Auto | Start the NBTApps agent in iDrive. The installer verifies and installs the signed package, then selects USB mode. The standalone installer is linked for cars without the agent. |
| NBT Evo (iDrive 6) | CarPlayDeck | Adds CarPlay navigation settings under Media/Radio. Requires active CarPlay and a supported cluster/HUD. Use **Check compatibility** for the package’s on-unit preflight. |
| NBT Evo (iDrive 6) | Wired CarPlay | Requires activated factory CarPlay and a paired iPhone. Installs the USB bridge and PCM audio support. Restart iDrive to start the USB service. Turn Wi-Fi off in iPhone Settings and connect to the data USB port. If iDrive has stopped looking for the phone, select Apple CarPlay in Mobile devices. Firmware-specific cluster track metadata is separate. |
| EntryNav / EntryNav2 | Phone projection | No supported package among these projects. The EntryNav2 vehicle menus remain available in Install menus. |
