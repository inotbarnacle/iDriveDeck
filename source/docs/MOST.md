# MOST fallback

On some cars the head unit has no route to the HSFZ diagnostic gateway. Without it the workers cannot connect, so the gauges stay blank and map or code requests fail. Workers with fallback can then reach the DME through the head unit's own UDS tunnel over MOST.

## Car Data Service

The NBT Evo full-screen gauges also subscribe to BMW Car Data Service. The head unit publishes these vehicle readings independently of the diagnostic transport. Fresh diagnostic readings take precedence, with supported CDS data supplying unavailable RPM, speed, coolant and oil temperatures, engine torque, acceleration and hybrid state of charge. The N57 profile keeps its pinned diagnostic channels separate. Missing, stale or rejected N57 samples are never filled from CDS. Available values vary by car and app. Boost pressure, oil pressure and fault memory require diagnostic access. EntryNav2 also uses CDS where supported and its diagnostic workers use Ethernet.

## Workers

| Worker | DSI client name |
| --- | --- |
| BoostDeck (`boostdeck-collector-qnx`) | `boostdeck` |
| ShiftDeck (`shift-deck-qnx`) | `shiftdeck` |
| MHD Maps (`mhd-maps-qnx`) | `mhdmaps` |
| Engine codes (`engine-codes-qnx`) | `enginecodes` |

Bootmod3, MG Flasher and xDrive status reads can also attempt MOST. Bootmod3 burble writes require HSFZ because they exceed the tunnel frame limit. See [experimental xDrive access](#experimental-xdrive-access) for the N57 control policy.

## When a worker switches

- A loop worker (BoostDeck, ShiftDeck) switches after 5 failed HSFZ connections or lost sessions in a row. A one-shot worker (MHD Maps, engine codes) switches after 1.
- With no `--host`, a worker goes straight to MOST. The plugins always pass the gateway address, so on a car the switch follows failed connects.
- Automatic loop workers can fall back to MOST even after HSFZ has worked earlier in the session. For pinned N57 telemetry, a failed batch counts once and a validated batch resets the counter. A one-shot operation stays on HSFZ once connected, including during readback.
- A failed MOST open is closed. A loop worker goes back to HSFZ and tries MOST again after 30 s. For a one-shot worker the failure is final.
- Once on MOST, a worker stays there until it is restarted. If the tunnel drops, a loop worker exits and the plugin starts a new one.

The standard and full-screen diagnostic workers use automatic fallback by default where supported, including when Android Auto is installed independently. The dashboard workers accept a transport override for testing.

## Packaged controls

- **Bootmod3 Suite** can switch maps, request exhaust flap position, and set Active Sound over MOST on a recognized CustomROM. Burble presets require HSFZ because the complete write is larger than the tunnel limit.
- **MHD+ Suite → Options → Exhaust Flap** uses the same DME commands as the previous worker and falls back through MOST when the HSFZ connection fails.
- **xDrive Control** status reads try HSFZ first, then experimental MOST. N57 mode changes can try MOST only when the initial HSFZ connection fails and a DDE identity pin is configured. All existing owner/vehicle checks are required before a single mode write; a connected HSFZ transaction never changes transport midway.

The workers switch transport before sending a control request. A rejected or unconfirmed request is reported to the menu.

## What goes over MOST

- The DME (`0x12`) supports the general diagnostic tunnel. Other ECUs can be queried for supported `22` reads, subject to vehicle and ECU support. The pinned N57 profile keeps EGS transmission temperature on HSFZ. The xDrive DIDs listed below require the dedicated status or control path.
- Requests use routine `0x0F0B` on FBlock `0x06`, instance `0xF0`, FktID `0x050`, with diagnostic source `0x63`, through `DSYSMOSTServer`.
- A request waits the larger of its own timeout and 2 s. A pending reply extends that up to 5 s in all.
- A reply holds at most 512 bytes, about 127 fault codes. A longer code reply is dropped and shows "No valid code response". A reply that fills all 512 bytes adds "More codes may exist".
- ShiftDeck and the gauges refresh more slowly on MOST. BoostDeck sends each new value as soon as it is read.

## Sharing the tunnel

Workers share the loopback diagnostics lease, as they do on HSFZ. On MOST a loop worker holds it for one request or one atomic N57 batch at a time and waits up to 300 ms for it. A one-shot worker holds it for its whole run and waits up to 3 s for it at startup. When a loop worker sees that another worker is waiting, it steps aside before its next request.

## Library and limits

- The DSI library is opened with `dlopen` only when a worker falls back, first by name and then from `/opt/sys/lib`. Nothing links against it. If it or one of its functions is missing, MOST stays off for that process. The plugins add `/opt/sys/lib` to the workers' library path.
- A DSI send has no timeout, so `alarm()` bounds each loop on MOST at 60 s and the stop after SIGTERM at 15 s. On SIGTERM a worker unregisters its target and client before it exits.

## Status

### Experimental xDrive access

Static analysis of the stock `006_016_002` NBTCarHU shows `DiagnosticsChannel`
using the same nominal `06/F0/050`, routine `0F0B`, with an inner ECU address
`10` for VCM `22 3F04` and `22 100B` reads. This establishes a non-DME caller;
it does not establish physical routing or write access to DSC, LMV or EGS.
On one parked N57 vehicle, five consecutive status reads and an
AWD/RWD/AWD cycle with independent LMV readback passed with ENET removed.
The owner subsequently verified the NBT Evo menus with and without ENET and
accepted bundle `11d1aa2` after restarting the head unit on 2026-11-29.
The path remains experimental; read failure never implies AWD or RWD.

The xDrive worker holds the existing diagnostic lease and HUD arbitration
through DSI teardown, bounds waits, and checks the reply ECU and UDS prefix.
Status requests never change the mode. MOST additionally restricts status
reads to the DSC and LMV allowlist.
The separate MOST control policy permits only DSC/LMV status, EGS F150/4306/DA27,
DDE F150/F190, and the existing F303 clear/define/read for an atomic N57
RPM/speed pair (5955/4C14). The worker checks owner-VIN, pinned DDE,
DSC_25 0F1860, LMV 0F1480, EGS 0F14B0, both Park fields, engine running and
exact zero speed. The entire Park/identity/drive snapshot must take at most
750 ms; the same deadline expires the write authorization. It then arms one
exact `2E DBE1 00/01` request. Authorization is consumed before I/O, even on a
timeout. No write retry, session/security manipulation or mid-command fallback
is allowed. A positive ACK alone is not success: LMV must confirm the requested
mode. Inaccessible EGS, any failed check or a slow snapshot blocks switching.
HSFZ and unpinned/non-N57 profiles retain their existing control checks and
transport behavior. The observed MOST routing and latency allowed the guarded
cycle on that vehicle; other configurations still need their own validation.
This is not a universal wireless xDelete claim.

- MOST latency may differ from ENET.
- On our own car (2018 320i, N20, NBT EVO), the same tunnel worked fine in our own custom port for DME `22` reads with nothing plugged into OBD.
- OBD `01`, `2F` (maps, exhaust flap, Max Cooling), `19`/`14` and the session change `10` before a refused clear are untested over MOST.
- Two DSI clients at once are untested on a car. This can happen briefly on page switches.
- Earlier upstream simulator smoke tests loaded the DSI library and connected to `DSYSMOSTServer`, but got "no target" because that simulator had no tunnel. Two workers opened DSI there and closed cleanly. Those observations predate the physical N57 validation above.

## Host tests

Host builds use a fake DSI library selected by `ID6_FAKE_MOST`:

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
