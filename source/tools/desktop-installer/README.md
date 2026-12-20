# Build the iDriveDeck desktop installer

Use Go 1.27.3 or newer, Python 3 with Pillow and the macOS command-line tools.
For a stock build, use the matching [release payloads](../../docs/RELEASE-BUILD.md).
The installer embeds the verified CarPlayDeck archives and includes HUDDeck
when its folder is present in the full-screen bundle.

## Build with the N57 profile

The 0.8.0 desktop installer selects full-screen apps on NBT Evo. Build the
[native N57 candidate](../../docs/N57.md) and the [full-screen apps](../../fullscreen/README.md)
from the same commit. Supply the full-screen bundle containing the rebuilt
`ID6LibraryLab` runtime, all `ID6Full*` companions and `HUDDeck`. Include the USB
updater and its public verification key in the runtime folder. Keep the verified
EntryNav2 archives and their `SHA256.json` in a separate directory.

Run the following commands from this directory with your build paths.

```sh
python3 stage-payload.py ../../.. /absolute/path/to/gaugedeck-fileops \
  --candidate /absolute/path/to/candidate.zip \
  --fullscreen /absolute/path/to/fullscreen-bundle \
  --entrynav /absolute/path/to/entrynav
sh build-release.sh template /absolute/path/to/output
```

Staging rejects an N57 candidate without the full-screen build, missing recording
controls or incompatible N57 workers. These checks catch mixed stock inputs.
Keep the matching build reports to verify the provenance of both builds.
Staging preserves the full-screen SportDeck collector. Installation leaves
`PowerDeck.last.csv`, the DDE profile and xDrive owner settings in place.
The candidate does not provision vehicle identifiers or enable xDrive changes.

The release script runs the Go tests, creates an ad-hoc signed universal macOS
application and builds the two Windows executables.
