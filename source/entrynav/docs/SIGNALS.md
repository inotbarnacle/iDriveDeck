# Reference signal definitions

These are the reference Gen 1 B58/340i candidates in the current source. They are not a compatibility list for other engines. Requests use HSFZ TCP port 6801 and UDS service `22` unless marked OBD. Positive UDS replies start with `62` plus the requested DID. The table describes the data bytes after that prefix.

| Display | ECU | DID or PID | Reference conversion |
| --- | --- | --- | --- |
| Boost | DME `12` | `4205` and `4201` | Two big-endian bytes each. Absolute kPa is raw ÷ 128, ambient kPa is raw ÷ 256. The collector subtracts ambient and converts to psi. |
| AFR | DME `12` | `5889` | Two bytes. Lambda is raw × 16 ÷ 65535, then converted to gasoline-equivalent AFR. |
| Ignition timing | DME `12` | `4A49` | Two signed big-endian bytes ÷ 10. The reference `FFFF` was ambiguous and stays blank. |
| Intake air | DME `12` | `580F` | One byte, raw × 0.75 − 48 °C. `FF` is rejected. |
| Transmission temperature | EGS `18` | `DA12` | Two big-endian bytes, raw − 48 °C. |
| Rail pressure | DME `12` | `56D7` | Two big-endian bytes, raw ÷ 50 bar. |
| Oil pressure | DME `12` | `586F` | Two big-endian bytes, raw ÷ 1000 bar. |
| Coolant temperature | DME `12` | `4300` | Two big-endian bytes, raw ÷ 10 − 273.15 °C. |
| ShiftDeck RPM | DME `12` | OBD `01 0C` | Two big-endian bytes ÷ 4. |
| ShiftDeck speed | DME `12` | OBD `01 0D` | One byte in km/h, displayed in mph. |

The worker enforces data length, plausibility limits, and freshness. Look at the code for exact bounds and units. An OBD PID and a BMW DID are distinct requests with distinct reply formats. [Request table](../src/collector.c) · [Decoder](../src/gauge_core.c)

## Other engines and gearboxes

BoostDeck asks the DME and the EGS for their identification (`22 F150`). A DME with a row in [dme_signal_table.h](../src/ports/dme_signal_table.h) is read with that row's DIDs and scaling instead of the B58's. A reading that has no DID, or whose DID is refused, comes from its standard PID: `01 33` ambient, `01 0B` boost, `01 24` lambda, `01 0E` timing, `01 0F` intake air, `01 23` rail pressure and `01 05` coolant. Oil pressure has no PID, so it stays blank on an engine without a DID for it. Only PIDs that the DME lists in `01 00` and `01 20` are requested, because some DMEs stay silent on the others. A DME that is asleep or "busy" is asked again, so a lost reply doesn't put an engine on the wrong requests.

An EGS with a row in [egs_signal_table.h](../src/ports/egs_signal_table.h) is read with that row, any other with `DA12`. If an EGS that is awake gives nothing for `22 F150` or for the row's DID three times in a row, `DA12` is used instead. A car whose EGS never answers, such as one with a manual gearbox, is asked less and less often, down to once a minute, so the missing reply doesn't hold up the other gauges. WarmDeck uses the same rules and then needs only oil and coolant.

These tables and [egs_state.h](../src/ports/egs_state.h) are copies of the NBT Evo version's. `tools/sync_xdrive.py` updates them. They come from signal research, and most rows haven't been read on a car. [MINI F56](../../docs/MINI-F56.md) lists the rows for that car.
