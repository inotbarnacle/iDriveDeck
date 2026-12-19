# EngineCodes • status and scan coverage

The standard ID5/ID6 plugin shows the raw engine DTC and status byte on the left. Each set, supported flag has its own meaning. The header counts matching records. A single record may occupy several display lines. Use **Next page** to continue. Existing descriptions follow the flags where available. A generic engine description is not an ECU-specific diagnosis.

## Example

With all flags available, a synthetic record previously shown as `ABC123   Active` becomes

    ABC123  [0x89]    Last test failed, Confirmed
    ABC123  [0x89]    Warning indicator requested

With ECU availability `08` the same raw record shows only `Confirmed`. A confirmed DTC alone does not establish present or historical status. A request for an indicator does not show whether the driver saw a warning. Status does not provide dates, distance, frequency, cause or evidence of repair.

A second example shows why both masks matter. For status `60` with availability `FF`, bit `20` matches the standard `AF` read. The display also shows bit `40` because the ECU supports it. The owner sees both **Failed since clear** and **Test incomplete this cycle**. A pending/confirmed-only read would miss that record.

## Reading the masks

The header shows the requested scan mask and the ECU's status availability in hex, or names a narrower pending/confirmed scope. A returned record matches if any bit in `raw & request & available` is set. Interpret the matching record using `raw & available`, including supported flags outside the request. A zero intersection between request and availability provides no coverage. An empty result concerns only the covered engine flags. Rejections and missing or malformed responses are errors.

| Bit | Meaning when set and available |
| --- | --- |
| 01 | Last evaluation failed |
| 02 | Failed during this operation cycle |
| 04 | Pending |
| 08 | Confirmed |
| 10 | Test not completed since clear |
| 20 | Failed since clear |
| 40 | Test not completed this operation cycle |
| 80 | Warning indicator requested |

The selection is still `19 02 AF` on ECU 12. Only NRC 31 triggers the normal read fallback `19 02 0C` for pending or confirmed records. The result cap, tunnel truncation warning and raw trace are unchanged. See [AUTOSAR Diagnostics, DTC status bits](https://www.autosar.org/fileadmin/standards/R21-11/AP/AUTOSAR_SWS_Diagnostics.pdf#page=28).

## Compatibility and checks

The plugin passes `ID6_DTC_STATUS=1` in the read child's environment only. On success the worker replaces its summary with `DTC1 <request hex> <availability hex> <decimal count>`. Record lines remain `XXXXXX  status SS`. Default CLI and clear/recheck output remain unchanged. Older plugins do not opt in. Older workers ignore the hint. Without availability the new plugin retains the original summary and shows raw values and available descriptions without guessing flags. No additional request, layout or resource changes. Fullscreen and EntryNav use separate code paths.

From `source/native`, run `make test`. For a focused check run the following commands.

```sh
make build/engine-codes build/test-engine-status
./build/test-engine-status
python3 -B tests/test_drive_apps.py DriveAppsTest.test_engine_status_header_and_unchanged_requests
```

These checks use synthetic data, a fake display and loopback diagnostics. Verify actual font fit, page transitions and worker environment propagation on the target before release.
