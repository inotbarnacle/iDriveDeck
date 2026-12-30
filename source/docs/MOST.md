# MOST fallback

On some cars the head unit has no route to the HSFZ diagnostic gateway. Without it the workers cannot connect, so the gauges stay blank and map or code requests fail. Workers with fallback can then reach the DME through the head unit's own UDS tunnel over MOST.

## Car Data Service

The NBT Evo full-screen gauges also subscribe to BMW Car Data Service. The head unit publishes these vehicle readings independently of the diagnostic transport. Fresh diagnostic readings take precedence, with supported CDS data supplying unavailable RPM, speed, coolant and oil temperatures, engine torque, acceleration and hybrid state of charge. Available values vary by car and app. Boost pressure, oil pressure and fault memory require diagnostic access. EntryNav2 also uses CDS where supported. Its workers have [their own way to MOST](#entrynav2).

## Workers

| Worker | DSI client name |
| --- | --- |
| BoostDeck (`boostdeck-collector-qnx`) | `boostdeck` |
| ShiftDeck (`shift-deck-qnx`) | `shiftdeck` |
| MHD Maps (`mhd-maps-qnx`) | `mhdmaps` |
| Engine codes (`engine-codes-qnx`) | `enginecodes` |

Bootmod3, MG Flasher and xDrive status reads can also attempt MOST. Bootmod3 burble writes exceed the tunnel frame limit, while xDrive control writes target the DSC and transfer case. These operations require HSFZ.

## When a worker switches

- A loop worker (BoostDeck, ShiftDeck) switches after 5 failed HSFZ connections or lost sessions in a row. A one-shot worker (MHD Maps, engine codes) switches after 1.
- With no `--host`, a worker goes straight to MOST. The plugins always pass the gateway address, so on a car the switch follows failed connects.
- Automatic loop workers can fall back to MOST even after HSFZ has worked earlier in the session.
- A failed MOST open is closed. A loop worker goes back to HSFZ and tries MOST again after 30 s. For a one-shot worker the failure is final.
- Once on MOST, a worker stays there until it is restarted. If the tunnel drops, a loop worker exits and the plugin starts a new one.

The standard and full-screen diagnostic workers use automatic fallback by default where supported, including when Android Auto is installed independently. The dashboard workers accept a transport override for testing.

## Packaged controls

- **Bootmod3 Suite** can switch maps, request exhaust flap position, and set Active Sound over MOST on a recognized CustomROM. Burble presets require HSFZ because the complete write is larger than the tunnel limit.
- **MHD+ Suite → Options → Exhaust Flap** uses the same DME commands as the previous worker and falls back through MOST when the HSFZ connection fails.
- **xDrive Control** requires HSFZ for DSC, transfer case and transmission diagnostics. The shared MOST tunnel reaches only the DME.

The workers switch transport before sending a control request. A rejected or unconfirmed request is reported to the menu.

## What goes over MOST

- The DME (`0x12`) supports the general diagnostic tunnel. Other ECUs can be queried for supported `22` reads. Available signals depend on the vehicle and ECU responses.
- Requests use routine `0x0F0B` on FBlock `0x06`, instance `0xF0`, FktID `0x050`, with diagnostic source `0x63`, through `DSYSMOSTServer`.
- A request waits the larger of its own timeout and 2 s. A pending reply extends that up to 5 s in all.
- A reply holds at most 512 bytes, about 127 fault codes. A longer code reply is dropped and shows "No valid code response". A reply that fills all 512 bytes adds "More codes may exist".
- ShiftDeck and the gauges refresh more slowly on MOST. BoostDeck sends each new value as soon as it is read.

## Sharing the tunnel

Workers share the loopback diagnostics lease, as they do on HSFZ. On MOST a loop worker holds it for one request at a time and waits up to 300 ms for it. A one-shot worker holds it for its whole run and waits up to 2 s for it at startup. When a loop worker sees that another worker is waiting, it steps aside before its next request.

## Library and limits

- The DSI library is opened with `dlopen` only when a worker falls back, first by name and then from `/opt/sys/lib`. Nothing links against it. If it or one of its functions is missing, MOST stays off for that process. The plugins add `/opt/sys/lib` to the workers' library path.
- A DSI send has no timeout, so `alarm()` bounds each loop on MOST at 60 s and the stop after SIGTERM at 15 s. On SIGTERM a worker unregisters its target and client before it exits.

## Status

- MOST latency may differ from ENET.
- On our own car (2018 320i, N20, NBT EVO), the same tunnel worked fine in our own custom port for DME `22` reads with nothing plugged into OBD.
- OBD `01`, `2F` (maps, exhaust flap, Max Cooling), `19`/`14` and the session change `10` before a refused clear are untested over MOST.
- Two DSI clients at once are untested on a car. This can happen briefly on page switches.
- This port has not run on a car. On the NBT EVO simulator every worker loaded the DSI library, connected to `DSYSMOSTServer` and got "no target", because the simulator has no tunnel. Two workers opened DSI at the same time there and closed cleanly.

## EntryNav2

On EntryNav2, BoostDeck, ShiftDeck, WarmDeck, LaunchDeck and Engine Fault Codes can send the same messages through the same tunnel. A MINI needs this: its head unit can't rely on the gateway without the ENET cable. The client is [most_link.c](../entrynav/src/ports/most_link.c). It loads the head unit's own `libvmostclient.so.1` at run time, which talks to the MOST service `vmostd`.

- **Ethernet comes first.** After three failures in a row, a worker asks the engine computer for `01 00` over MOST. If that is answered and the gateway still gives nothing, the worker uses MOST until it is restarted. Engine Fault Codes needs only one failure.
- The file `/tmp/entrynav-apps-most` notes that MOST was the way. The next worker then tries Ethernet only once. A reply over Ethernet deletes the note, and a restart of the head unit empties `/tmp`.
- When neither way answers, as with the ignition off, a worker keeps trying the gateway and looks at MOST every 5 seconds.
- A request waits as long as over Ethernet, but at least 1 second. When the computer replies that it needs more time, that can become 5 seconds in all. If the tunnel is busy, the request is repeated after 60 ms.
- The engine computer gets the same requests as over Ethernet, and every other computer only `22` reads. A request to clear the fault codes is never repeated.
- The library's calls have no time limit, so `alarm()` ends a worker that hangs in one. When its link breaks, a worker ends as well, and the app starts a new one: after a failure, the library aborts the process that tells it to disconnect.
- HybridDeck, Road Jet, BEAMer, xDrive Control and the tuning menus still need the gateway.

`setup.sh gateway` and the installer tell whether the engine computer answers over MOST.

This has not run on a car. The library's functions and its message layout are the ones that CarPlayDeck's `hud_bridge` uses on EntryNav2. How the library fails is known from [EntryNav2-Android-Auto](https://github.com/Jiraiya43/EntryNav2-Android-Auto), which uses it in cars. That the tunnel answers in a MINI is known from [MINIStats](https://github.com/cerary/MINI-EntryNav2-MINIStats) in an F56 and the [MINI fork of iDriveDeck](https://github.com/zerionz/iDriveDeck) in an F57. None of their code is included. `entrynav/tests/test_most.py` runs the real workers with a stand-in for the library and a simulated car.

## Host tests

Host builds for NBT Evo use a fake DSI library selected by `ID6_FAKE_MOST`:

- unset: no library
- `up`: a DME answering every request the workers send
- `drop`: the link is lost at the fifth request
- `no-server`: the library loads but no server answers
- `mhd-refuse`: `up`, but the map request is refused with NRC `31`
- `codes-512`, `codes-513`: `up`, but the code read returns 127 codes in 512 or 513 bytes

`ID6_FAKE_MOST_DELAY_MS` (up to 2000) slows each reply and the close by that many milliseconds. `make -C native test` runs these.

```sh
boostdeck-collector-qnx --host 169.254.x.y --transport hsfz   # never MOST
boostdeck-collector-qnx --transport most --trace              # MOST only
boostdeck-collector-qnx --host 169.254.x.y                    # auto
```
