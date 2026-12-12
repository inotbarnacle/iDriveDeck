#!/bin/sh
set -eu
cd "$(dirname "$0")"
installer="$PWD"
version=0.7.20
template="$(cd "$1" && pwd)"
mkdir -p "$2"
out="$(cd "$2" && pwd)"
dist=$(mktemp -d)
trap 'rm -rf "$dist"' EXIT
cp -R "$template/." "$dist"
export CGO_ENABLED=0
go test -count=1 ./...
GOOS=darwin GOARCH=arm64 go build -trimpath -o "$dist/mac-arm64" .
GOOS=darwin GOARCH=amd64 go build -trimpath -o "$dist/mac-amd64" .
GOOS=windows GOARCH=amd64 go build -trimpath -o "$dist/windows/x64/ID6AppsInstaller.exe" .
GOOS=windows GOARCH=arm64 go build -trimpath -o "$dist/windows/arm64/ID6AppsInstaller.exe" .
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
file "$dist/windows/"*/ID6AppsInstaller.exe
for target in mac windows; do
    cp "$installer/Installer-Quick-Start.md" "$dist/$target/README.md"
    cp "$installer/../../third-party/CalgonDD-Custom-ID6-Apps-LICENSE.txt" "$dist/$target/Licenses/"
    cp "$installer/Licenses/Wired-CarPlay-Sources.zip" "$dist/$target/Licenses/"
    cp "$installer/Licenses/CarPlayDeck-"* "$dist/$target/Licenses/"
    if ! find "$dist/$target" -iname '*NBT-AAD*' | grep -q .; then
        cp "$installer/Licenses/"NBT-AAD-* "$dist/$target/Licenses/"
    fi
done
(cd "$dist/mac" && ditto -c -k --sequesterRsrc . "$out/ID6Apps-Installer-v$version-macOS.zip")
(cd "$dist/windows" && zip -q -9 -X -r "$out/ID6Apps-Installer-v$version-Windows.zip" .)
unzip -tq "$out/ID6Apps-Installer-v$version-macOS.zip"
unzip -tq "$out/ID6Apps-Installer-v$version-Windows.zip"
