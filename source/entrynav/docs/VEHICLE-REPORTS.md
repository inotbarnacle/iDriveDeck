# F48 LCI (UKL2) vehicle observations — EntryNav2

Owner report for a BMW X1 F48 LCI, model year 2020, 20i xDrive (B48), with the EntryNav2 head
unit. Recorded parked, ignition on, engine off, over a wired ENET cable. All eight EntryNav2
menus installed at 0.1.3-test.1 and intact (`md5sum -c`: 10/10 per app).

## Setup

| | |
| --- | --- |
| Chassis | F48 LCI (UKL2), MY2020 |
| Engine | B48, 20i xDrive |
| Head-unit firmware | `202402191339` (profile `w2408c1r`, framework MD5s match exactly) |
| Display | 1440 x 540 |
| Conditions | Parked, ignition on, engine off, wired ENET |

## ECU identification (`22 F1 50`)

| ECU | Index | `f150_table.h` | Status in code |
| --- | --- | --- | --- |
| `0x12` DME | `0F25A2` | `DME8FF_R` | supported |
| `0x18` EGS | `0F23A0` | `GSAW02FH` | gear/selector path checks `0F14B8` only |
| `0x19` transfer case | `0F2190` | **`LMV_F45`** | `identify_transfer_case()` accepts only `0F1480` / `0F2180` |
| `0x29` DSC | `0F1970` | **absent** | not in `dsc_control_table` |
| `0x39` VIP | no response | — | — |
| `0x40` FEM | `0F19C0` | n/a (no `0x40` rows) | BEAMer expects `0F16B0` |

## xDrive Control

The transfer case index `0F2190` is already present in `f150_table.h` as `LMV_F45`, but
`identify_transfer_case()` in `src/ports/xdrive_control.h` accepts only `0F1480` and `0F2180`.
The DSC index `0F1970` appears in neither `f150_table.h` nor `dsc_control_table.h`, so
`dsc_control_row()` returns NULL and `Refresh mode` reports `Unsupported DSC 0F1970`.

Independently of the table, the transfer case rejects both drive-mode identifiers:

```
ECU 19  22 DB 32  ->  7F 22 31
ECU 19  22 40 02  ->  7F 22 31
```

`7F 22 31` (requestOutOfRange) is returned in the default session and after a successful
extended session (`10 03` -> `50 03 00 32 01 F4`). So the drive mode cannot be read on this
transfer case with the current identifiers, regardless of whether the DSC is added to the table.

The DSC itself does answer its control register:

```
ECU 29  22 DB E1  ->  62 DB E1 01
```

No write was attempted. This may overlap with #339.

## BEAMer

`supported()` in `src/ports/workers/beamer_worker.c` requires `22 F1 50` to return exactly
`62 F1 50 0F 16 B0`. This car returns `62 F1 50 0F 19 C0`, so the app reports
`Lighting module profile unavailable` (`'U'`).

The second half of the same check passes:

```
ECU 40  22 D5 42  ->  62 D5 42 00 01 00 01 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
```

So only the part-number comparison fails. No lighting write was attempted and no claim is made
that the `0F16B0` lamp mapping is correct for `0F19C0`.

## Gateway reachability

`setup.sh gateway` found nothing from the head unit. The gateway does answer the HSFZ
identification broadcast (UDP 6811) when that broadcast is sent from a laptop on the ENET cable,
returning `DIAGADR10` and its own address. From the head unit:

- the gateway's address does not resolve on `vbr0` (ARP `FAILED`), with the MAC primed statically
  from the identification reply as well
- `vbr0` bridges `eth0` and `icec0` only
- no HSFZ listener answered on `vbr0.73`, `vbr0.77` or `vbr0.80`; the only hosts that accept
  TCP 6801 on those VLANs are the head unit's own addresses
- the firewall is not the cause: the installed rules permit ICMP and TCP 6801 to any address, and
  the three `entrynav-*.rules` rules were confirmed in force

With a TCP relay on the laptop forwarding `6801` to the gateway, `setup.sh gateway <laptop-ip>`
saved normally and reported `the DME replied to OBD 01 00`, so the plugins, firewall rules and
worker path are all functional. Only the head-unit-to-gateway path is missing.

**Caveat:** every probe above was taken with the ENET cable attached. A tester on the OBD port may
cause the gateway to dedicate its Ethernet to the diagnostic port, so the cable itself could be
responsible, and `169.254.117.120` may be only its OBD-side address. This was not tested with the
cable removed.

## Which readings work

With the relay in place and the gateway reachable, the owner reports **all installed menus
working**: Engine Fault Codes, BoostDeck, ShiftDeck, WarmDeck, LaunchDeck and Road Jet. The two
exceptions are the two described above, and both report their own status rather than failing
silently:

| Menu | Result |
| --- | --- |
| Engine Fault Codes | working |
| BoostDeck | working |
| ShiftDeck | working |
| WarmDeck | working |
| LaunchDeck | working |
| Road Jet | working |
| BEAMer | `Lighting module profile unavailable` (FEM `0F19C0`) |
| xDrive Control | `Unsupported DSC 0F1970` |

The xDrive result was determined from the identification reads above rather than from a screen
test. `ID6-PORTS.md` notes that EGS `0F14B8` reports Park through its selector position; this car
reports EGS `0F23A0`, so the Park gate would not pass on this chassis either.

## Suggestions

1. **Report the FEM index when BEAMer does not recognise the module.** xDrive Control reports
   `Unsupported DSC %06X`, which makes an owner report actionable in one step. BEAMer returns the
   single-byte code `'U'`, which maps to a fixed string and discards the index, so identifying
   `0F19C0` required a separate diagnostic session outside the app. Surfacing the index would need
   the worker to emit more than one byte, so it is not a small change, but it would make every
   future unsupported-lighting report self-describing.

2. **`LMV_F45` is already in the research data.** Wiring `0F2190` into
   `identify_transfer_case()` is a read-only change backed by `f150_table.h`. It would not help
   this car, because `22 DB 32` is refused, so it is noted rather than proposed.

No code change is proposed here. Per `dsc_control_table.h`, adding a DSC row does not enable
writing to it, and enabling BEAMer for `0F19C0` would widen an ECU write to a module with no
validated control read. Both need a car-verified read this report cannot provide.
