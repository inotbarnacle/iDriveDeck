# AgentReadMe

## Select the apps

Ask the owner for their choice of **MHD+ Suite** or **Bootmod3 Suite**, and whether they want **xDrive Control (experimental)**. Install only the selected tuning menu. Install xDrive Control (experimental) only when selected. BoostDeck, ShiftDeck, and Engine Fault Codes are independent apps.

## Identify the car

1. Confirm the installation is authorized and the car is parked, with iDrive awake. Connect wired ENET and identify the computer's ENET address, diagnostic gateway address, and head-unit SSH address.
2. Use an unlock tool that supports the exact unit, such as [Bavarian SSH Client](https://ssh.bavarian-aa.uk/). Verify the SSH host key and use locally supplied credentials.
3. Read the exact NBTevo software code, the active panel resolution (LayerManager screen 0), and SHA-256 hashes of both files under /opt/hmi/ID5/lib. Use the [read-only capture utility](source/tools/capture_headunit.py) when you need a structured report.

On some units SSH lands on the Jacinto processor (`uname -a` reports `hu-jacinto`), not the HMI OMAP, and `/opt/hmi/ID5/lib` is empty on that node. The HMI files are then reachable read-only over Qnet under `/net/hu-omap/fs/sda0/...`, and OMAP commands run with `on -f hu-omap`. The capture utility detects this and reads the right paths automatically. See [Split-node units](source/docs/PORTING.md#split-node-units).

For a MINI F56, start with [the F56 guide](source/docs/MINI-F56.md): that model came with several head units, and not all of them can run iDriveDeck.

The reference dashboard build uses **NBTevo_N18032I** at **1280 × 480**. The desktop installer verifies both live framework hashes against an approved pair before staging. It accepts firmware variants that share that pair. See [Dashboard compatibility](source/docs/COMPATIBILITY.md) for the captured profiles and their validation.

| File | SHA-256 |
| --- | --- |
| libAppFramework.A.so | 93f4c7ab7e59c0adf7923b9b491de06165ba9d97bbe7412292e7ddc418ca2123 |
| libCoreFramework.A.so | 64ba154c68c772f9ca779fc18507f5b34715be58ded4a198b8a62b90d16c3ee0 |

Check the gateway used by the payload, 169.254.21.3. For a different gateway, put its verified IPv4 address in /var/opt/hmi/data/ID5/gateway-ip.txt on the HMI node. The shared setting applies to the updated workers and overrides app-local gateway-ip.txt files. App-local files are still read when the shared file is absent. Without either file, supported workers try the reference gateway, then look for one HSFZ gateway on wired link-local ENET. Use the actual diagnostic gateway address for other subnets. Use the desktop installer to verify both live hashes and select the layout for the active display. If the framework pair has no approved match in the [compatibility matrix](source/docs/COMPATIBILITY.md), follow the [porting workflow](source/docs/PORTING.md) to verify compatibility. Native changes need the QNX SDP 6.5 Linux host tools and ARM GCC 4.4.2. Matching packaged binaries and compatible layout resource changes do not need QNX on the ENET computer.

Native builds require a legitimately licensed QNX SDP 6.5 toolchain. See
[Obtaining the QNX toolchain](source/docs/BUILD.md#obtaining-the-qnx-toolchain)
for official download and licensing contacts, version requirements, and host-only
development while a matching legacy entitlement is unavailable.

## Stage and verify

Download and extract the selected packages from [packages/](packages/). The dashboard ZIP contains BoostDeck, ShiftDeck, EngineCodes, and MhdMaps. Exhaust Flap is under MHD+ Suite → Options and uses the same gateway-ip.txt setting. When updating MhdMaps, move its earlier standalone ExhaustFlap plugin folder to the backup outside Plugins. Include MhdMaps only for the MHD choice. Bootmod3Suite and XDriveControl are separate ZIPs. MG Flasher (connector 116) and HybridDeck (connector 117) also have separate packages. Read their package notes for module and tune constraints. **DSC_25 0F1860 with LMV 0F1480 requires the engine running. The supported G-series DSCs require the engine off. All mode changes require confirmed Park and zero speed.** Install neither when the owner declines them.

Inventory /var/opt/hmi/data/ID5/Plugins for conflicting names and connector IDs. Back up any prior version being replaced to a separate directory outside Plugins. Stage complete app folders outside Plugins, upload over confirmed SSH, set the workers executable, and compare each readback with its local file before moving the folders into Plugins. Verify the final paths and bytes, and tell the owner where backups were saved. If anything fails, restore the previous folders before restarting. Do not add a second copy of an app.

After verification, have the owner hold the volume knob until iDrive goes dark, then check the selected menus while parked. Check live readings and settings. Menu installation alone does not verify an engine or drivetrain command. Get the owner's authorization before testing a command that changes ECU or drivetrain state.


## LaunchDeck

Install [LaunchDeck](packages/launchdeck.zip) as a separate plugin folder with connector ID 120. Use the same firmware and screen checks as BoostDeck. Its diagnostic worker is read-only and measures vehicle speed via OBD.

## Uninstall

Each app is one folder under /var/opt/hmi/data/ID5/Plugins. Keep each folder intact so its local settings, including gateway-ip.txt, can be restored.

| App | Folder |
| --- | --- |
| BoostDeck | BoostDeck |
| ShiftDeck | ShiftDeck |
| Engine Fault Codes | EngineCodes |
| MHD+ Suite (with Exhaust Flap and Max Cooling) | MhdMaps |
| Exhaust Flap from earlier standalone builds | ExhaustFlap |
| Bootmod3 Suite | Bootmod3Suite |
| MG Flasher | MgFlasher |
| HybridDeck | HybridDeck |
| xDrive Control (experimental) | XDriveControl |

1. Ask the owner which apps to remove. Leave every other folder in Plugins untouched.
2. While the menus still exist, have the owner put the car back in the state they want to keep. With the engine off, switch xDrive Control (experimental) back to AWD. Select the wanted map slot, exhaust flap, Max Cooling, Active Sound, and burble settings. Removing a menu does not undo a setting already sent to the DME or DSC.
3. Park the car, keep iDrive awake, and connect as in [Identify the car](#identify-the-car). On a split-node unit, use the OMAP address or the Qnet write path described in [Split-node units](source/docs/PORTING.md#split-node-units).
4. List Plugins and confirm that each folder to remove is one of the apps above. Move only those folders into a new backup directory outside Plugins, such as /var/opt/hmi/data/ID5/PluginBackups/<timestamp>. Keep the original folder names, avoid overwriting an existing backup, and record the backup path.
5. List Plugins again and verify that the removed folders are gone and the remaining ones are unchanged.
6. Have the owner hold the volume knob until iDrive goes dark. After the restart, check that the removed entries are gone from My Vehicle, the remaining apps still open, and the HUD shows no overlay.

To restore an app, make sure its folder name is available in Plugins, then move the intact folder back from the backup. Restart iDrive while parked and confirm that the restored menu opens.
