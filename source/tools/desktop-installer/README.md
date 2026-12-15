# Build the ID6Apps desktop installer

Use Go 1.27.3 or newer and Python 3 with Pillow. Building the macOS `.app`
bundle also requires macOS command-line tools (`lipo`, `plutil`, `codesign`,
and `ditto`); Linux and Windows archives can be built on either macOS or Linux.
Build the QNX programs using [the native build guide](../../docs/BUILD.md), or
extract `tools/gaugedeck-fileops` from the matching release QNX archive. The
package ZIPs in the repository's `packages/` are the source for the embedded
payload and display variants.

Run these commands from this directory, substituting the helper and output paths.

```sh
python3 stage-payload.py ../../.. /absolute/path/to/gaugedeck-fileops
sh build-release.sh template /absolute/path/to/output
```

The release script runs the Go tests, makes an ad-hoc signed universal macOS
application (on macOS hosts), and builds the Windows (`x64`, `arm64`) ZIP and
Linux (`x64`, `arm64`) `.tar.gz` archives. Set `TARGETS` (for example,
`TARGETS="linux"` or `TARGETS="windows linux"`) to build a subset of targets.
For a quick local Linux build without packaging an archive, run
`CGO_ENABLED=0 go build -trimpath -o ID6AppsInstaller .`. CarPlay Advanced is
fetched from st1ng's pinned GitHub release on request.
