# Port BoostDeck to another car

A gauge can show `--` even when the menu works. A different ECU may reject a diagnostic identifier, return a different number of bytes, or use different scaling. Timeouts, the wrong gateway, an ECU that is asleep, and stale data can look the same on screen.

## 1. Record the setup

Record chassis, model year, engine family, DME and EGS identifiers if available, head-unit firmware, display resolution, and which readings work. Record whether ignition is on and whether the engine is off or idling. Keep the test parked. Use the diagnostic gateway IP and the computer's wired ENET IP from **Find car**. The SSH IP is a separate endpoint.

For an HMI port, use the [build guide](BUILD.md) to check both framework fingerprints and display geometry. A working menu and a responsive tachometer or speed readout are useful control observations, but they do not validate a particular DME identifier.

### Split-node units

NBT Evo is a two-processor unit: the Jacinto (`hu-jacinto`) talks to ENET, and the OMAP (`hu-omap`) runs the HMI. On some cars the SSH unlock lands on the Jacinto instead of the OMAP. Confirm with `uname -a`: `hu-jacinto` means split-node. On that node `/opt/hmi/ID5/lib` and `/opt/sys/etc` are empty or absent.

Read the HMI side read-only over Qnet from the Jacinto:

- Firmware code: `cat /etc/nbt_version.txt` (the Jacinto's own copy), or `on -f hu-omap cat /opt/sys/etc/nbt_version.txt`.
- Framework libraries and HMI version: under `/net/hu-omap/fs/sda0/...`. The OMAP's mount point varies: look under both `/net/hu-omap/fs/sda0/repository/istep/opt/hmi/ID5/lib` and `/net/hu-omap/fs/sda0/opt/hmi/ID5/lib`.
- OMAP commands (e.g. the display query): `on -f hu-omap sh -c "export LD_LIBRARY_PATH=/opt/sys/lib:/usr/lib:/lib; /opt/sys/bin/LayerManagerControl get screen 0"`.

The OMAP has its own ENET address (separate from the Jacinto's SSH address) and may be reachable directly; the gateway's head-unit lookup returns the Jacinto address. Read the OMAP address from the Jacinto with `on -f hu-omap /sbin/ifconfig` (the `169.254.x.x` entry on its HMI NIC). The [capture utility](../tools/capture_headunit.py) detects the Jacinto, picks the Qnet paths, and records `ssh_node`, `hmi_node_ip`, and `framework_dir` in its report.

Installing matters here too: the plugin directory `/var/opt/hmi/data/ID5/Plugins` lives on the OMAP. On a split-node unit, stage the app folders either over SSH to the OMAP's own address (`hmi_node_ip`) or over the Qnet write path from the Jacinto (`/var` resolves under `/net/hu-omap/fs/sda1/...`). The Jacinto's own filesystem is not the HMI.

After approval of the additional read, `capture_headunit.py --storage` can
record free-space counts for the HMI data filesystem. It runs `df` on the OMAP
for a split-node unit and reports unknown output as unavailable. See
[storage evidence](HEADUNIT-STORAGE.md) for the exact command and limits.

## 2. Capture a few explicit reads

### Identify the car and check our tables (`--verify`)

Before capturing by hand, let the probe do the first pass. It is read-only (it only builds `01`, `21 0A` and `22` requests),
needs the car parked with ignition on, and needs the computer's and the gateway's `169.254.x.x` addresses. Run it from `source/` so
it can read the tables in `native/src/common/`:

```sh
python3 tools/probe_signals.py --local 169.254.10.2 --gateway 169.254.10.3 --verify
```

`--verify` reads `22 F150` on the DME (12), EGS (18), transfer case (19) and DSC (29) and names each SGBD (`null` = not in
[`f150_table.h`](../native/src/common/f150_table.h) yet; see [F150.md](F150.md)). Then, per ECU:

- **Known SGBD:** it reads that SGBD's own DIDs from `dme_signal_table.h`, `egs_signal_table.h` or `dsc_control_table.h` and decodes
  them the way the workers do. For the DME it adds an OBD cross-check (coolant, intake air, MAP, baro, rail, timing, lambda). A
  signal with no verified DID is listed as such.
- **Unknown SGBD:** it says so, then reads the dme8ff_r defaults, every other DID in the DME tables (each decoded with every formula
  we hold, as a hint only) and the known gearbox temperature reads (`DA12`, `6000`, `DE31`, `6060`, `40A0`, `403D`, `210A`). Any
  answering DID is a candidate until it matches the dash or an OBD value.
- **DME `4650`:** read once as an unverified gearbox-temperature candidate (`raw * 0.75 - 48`, see [F150.md](F150.md)) beside the EGS reads. Compare it with them on a warm, driven car; cold, every temperature agrees.
- **Transfer case and DSC:** the mode reads `4002`, `DB32` and `DBE1`, the EGS Park state `DA2E`, and for the DSC whether
  `dsc_control_table.h` knows the index and has a verified write.

Post the JSON lines with the car's chassis, engine, gearbox and firmware. `--identify` alone sends only the four `22 F150` reads.

To look for DIDs of an SGBD we do not know, `--sweep FIRST LAST --ecu NN` reads a hex DID range on one ECU (about four per second,
for example `--ecu 18 --sweep 4000 4FFF`) and lists only the DIDs that answer. Compare every hit with an independent reading before
it goes in a table.

### Explicit reads

Exit BoostDeck and ShiftDeck and close other diagnostic clients so the probe has the gateway to itself. Start with RPM, standard OBD coolant, and the existing BMW coolant and oil-pressure candidates. Replace the example IPs with the detected IPs. This probe works with Python 3 on macOS or Windows and does not require head-unit SSH.

```sh
python3 tools/probe_signals.py --local 169.254.10.2 --gateway 169.254.10.3 --ecu 12 010c 0105 224300 22586f
python3 tools/probe_signals.py --local 169.254.10.2 --gateway 169.254.10.3 --ecu 18 22da12
```

On Windows use `py -3` if Python is installed with the launcher. The probe
bounds and spaces explicit `01` and `22` reads. It also allows the single
legacy temperature candidate `21 0A` on EGS address `18`.
Keep the address, request, complete response, test conditions, and independent
reading for each candidate.

For a parked GS7D36SG DCT capture, try `--ecu 18 22da12 210a` and optionally
`--ecu 12 224650` on the N55 DME. Record the EGS software ID and compare the
complete replies with ISTA's transmission oil temperature at two different
temperatures. Close each diagnostic tool before starting the other. OBDb lists
the legacy EGS read as an automatic transmission temperature signal. The
BMW PID research index lists the N55 DME read as unverified. Both candidates
need confirmation on the GS7D36SG before use in a dashboard.

| Observation | Next check |
| --- | --- |
| RPM and other reads time out | Verify the direct ENET adapter and gateway, ignition, and diagnostic contention. |
| `7f 22 31` | This request was rejected as out of range. Look up the relevant job for the specific ECU variant. |
| `7f 22 22` or other rejection | Record the code and current conditions. Check the job's prerequisites. |
| Positive reply, gauge stays blank | Check the returned data length, endian order, sentinels, bounds, and staleness logic. |
| Reading looks plausible | Compare with an independent readout across multiple points before enabling the decoder. |

Use an ECU-matched diagnostic definition or capture the request from a trusted logger you are authorized to use. Match the measurement meaning, ECU address, identifier, length, byte order, sign, offset, units, and invalid sentinels. Coolant can have several sensors. Oil pressure may be actual pressure, target pressure, or a switch state. When supported, `01 05` is a useful coolant reference and decodes as one unsigned byte minus 40 °C. The existing gauge uses the BMW candidate `22 43 00`. There is no universal oil-pressure read in this project.

## 3. Make the smallest decoder change

- Keep the existing profile usable. If a new ECU uses a different layout or scaling, add a distinct profile gated by verified ECU identification. Avoid choosing a formula solely because its result falls inside the display range.
- Update the request and ECU address in `native/src/workers/boost_deck_worker.c`, and the reply checks and conversion in `native/src/common/gauge_core.c`. Keep invalid or stale readings blank.
- Add a captured, de-identified positive fixture and a negative or invalid-length fixture in `native/tests/`. Run `make -C native test` and `python3 tools/test_probe_signals.py`.
- Change the layout only when needed. Use `tools/make_bars.py` or `make_drive_apps.py`, regenerate assets, and keep model IDs, image IDs, worker formats, and connector IDs consistent.
- Build and install with [BUILD.md](BUILD.md). While parked, compare the display with a trusted tool on the same car. Check the blank or stale state with diagnostics unavailable. Record the tested ECU and firmware separately from supported but untested combinations.

Share a minimal signal table and sanitized examples. Avoid uploading full vehicle captures, identifying data, or framework libraries.
