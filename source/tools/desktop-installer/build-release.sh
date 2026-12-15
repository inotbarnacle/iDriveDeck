#!/bin/sh
set -eu
if [ "$#" -lt 2 ]; then
    echo "Usage: $0 <template-dir> <output-dir>" >&2
    exit 2
fi
template="$(cd "$1" && pwd)"
mkdir -p "$2"
out="$(cd "$2" && pwd)"
cd "$(dirname "$0")"
installer="$PWD"
version=0.7.20
host_os="$(uname -s)"
if [ -z "${TARGETS+x}" ]; then
    if [ "$host_os" = "Darwin" ]; then
        targets="mac windows linux"
    else
        echo "Note: skipping macOS bundle on $host_os (macOS host required for lipo/plutil/codesign/ditto)." >&2
        targets="windows linux"
    fi
else
    targets="$TARGETS"
fi
want_mac=0
want_windows=0
want_linux=0
for target in $targets; do
    case "$target" in
        mac) want_mac=1 ;;
        windows) want_windows=1 ;;
        linux) want_linux=1 ;;
        *)
            echo "Error: unknown target '$target' (expected mac, windows, linux)." >&2
            exit 2
            ;;
    esac
done
if [ "$want_mac" -eq 0 ] && [ "$want_windows" -eq 0 ] && [ "$want_linux" -eq 0 ]; then
    echo "Error: no build targets selected." >&2
    exit 2
fi
if [ "$want_mac" -eq 1 ] && [ "$host_os" != "Darwin" ]; then
    echo "Error: mac target requires running on macOS (Darwin)." >&2
    exit 1
fi
dist=$(mktemp -d)
trap 'rm -rf "$dist"' EXIT
cp -R "$template/." "$dist"
stage_docs() {
    target="$1"
    mkdir -p "$dist/$target/Licenses"
    if [ "$target" = "linux" ]; then
        cp -p "$template/windows/Licenses/"* "$dist/$target/Licenses/"
    fi
    cp "$installer/Installer-Quick-Start.md" "$dist/$target/README.md"
    cp "$installer/../../third-party/CalgonDD-Custom-ID6-Apps-LICENSE.txt" "$dist/$target/Licenses/"
    cp "$installer/Licenses/Wired-CarPlay-Sources.zip" "$dist/$target/Licenses/"
    cp "$installer/Licenses/CarPlayDeck-"* "$dist/$target/Licenses/"
    if ! find "$dist/$target" -iname '*NBT-AAD*' | grep -q .; then
        cp "$installer/Licenses/"NBT-AAD-* "$dist/$target/Licenses/"
    fi
}
export CGO_ENABLED=0
go test -count=1 ./...
if [ "$want_mac" -eq 1 ]; then
    GOOS=darwin GOARCH=arm64 go build -trimpath -o "$dist/mac-arm64" .
    GOOS=darwin GOARCH=amd64 go build -trimpath -o "$dist/mac-amd64" .
    bundle="$dist/mac/ID6Apps Installer.app"
    mkdir -p "$bundle/Contents/MacOS"
    lipo -create "$dist/mac-amd64" "$dist/mac-arm64" -output "$bundle/Contents/MacOS/ID6AppsInstaller"
    plutil -replace CFBundleShortVersionString -string "${version%%-*}" "$bundle/Contents/Info.plist"
    plutil -replace CFBundleVersion -string 53 "$bundle/Contents/Info.plist"
    codesign --force --sign - "$bundle"
    codesign --verify --strict "$bundle"
    for arch in arm64 x86_64; do
        /usr/bin/lipo -archs "$bundle/Contents/MacOS/ID6AppsInstaller" | tr ' ' '\n' | grep -qx "$arch"
    done
    stage_docs mac
    rm -f "$out/ID6Apps-Installer-v$version-macOS.zip"
    (cd "$dist/mac" && ditto -c -k --sequesterRsrc . "$out/ID6Apps-Installer-v$version-macOS.zip")
    unzip -tq "$out/ID6Apps-Installer-v$version-macOS.zip"
fi
if [ "$want_windows" -eq 1 ]; then
    mkdir -p "$dist/windows/x64" "$dist/windows/arm64"
    GOOS=windows GOARCH=amd64 go build -trimpath -o "$dist/windows/x64/ID6AppsInstaller.exe" .
    GOOS=windows GOARCH=arm64 go build -trimpath -o "$dist/windows/arm64/ID6AppsInstaller.exe" .
    file "$dist/windows/"*/ID6AppsInstaller.exe
    stage_docs windows
    rm -f "$out/ID6Apps-Installer-v$version-Windows.zip"
    (cd "$dist/windows" && zip -q -9 -X -r "$out/ID6Apps-Installer-v$version-Windows.zip" .)
    unzip -tq "$out/ID6Apps-Installer-v$version-Windows.zip"
fi
if [ "$want_linux" -eq 1 ]; then
    mkdir -p "$dist/linux/x64" "$dist/linux/arm64"
    GOOS=linux GOARCH=amd64 go build -trimpath -o "$dist/linux/x64/ID6AppsInstaller" .
    GOOS=linux GOARCH=arm64 go build -trimpath -o "$dist/linux/arm64/ID6AppsInstaller" .
    chmod 0755 "$dist/linux/x64/ID6AppsInstaller" "$dist/linux/arm64/ID6AppsInstaller"
    file "$dist/linux/"*/ID6AppsInstaller
    file "$dist/linux/x64/ID6AppsInstaller" | grep -qi 'ELF 64-bit.*x86-64'
    file "$dist/linux/arm64/ID6AppsInstaller" | grep -qi 'ELF 64-bit.*aarch64'
    stage_docs linux
    linux_dir="ID6Apps-Installer-v$version-Linux"
    mkdir -p "$dist/linux-stage/$linux_dir"
    cp -Rp "$dist/linux/README.md" "$dist/linux/Licenses" "$dist/linux/x64" "$dist/linux/arm64" "$dist/linux-stage/$linux_dir/"
    rm -f "$out/$linux_dir.tar.gz"
    COPYFILE_DISABLE=1 tar -czf "$out/$linux_dir.tar.gz" -C "$dist/linux-stage" "$linux_dir"
    tar -tzf "$out/$linux_dir.tar.gz" | grep -qx "$linux_dir/x64/ID6AppsInstaller"
    tar -tzf "$out/$linux_dir.tar.gz" | grep -qx "$linux_dir/arm64/ID6AppsInstaller"
    tar -tzf "$out/$linux_dir.tar.gz" | grep -qx "$linux_dir/README.md"
fi
