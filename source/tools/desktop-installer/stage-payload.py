#!/usr/bin/env python3
"""Stage checked QNX packages and create compact RHMI artwork for the desktop installer."""
import argparse
import json
from fractions import Fraction
from hashlib import md5, sha256
from io import BytesIO
from pathlib import Path
import re
import shutil
import sys
import tarfile
import xml.etree.ElementTree as ET
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from menu_preview import SIZE as PREVIEW_SIZE, preview_directory
from paint_app_accents import accent_colors, add_appearance_swatches

GROUPS = {
    "dashboard": ("BoostDeck", "ShiftDeck", "EngineCodes", "MhdMaps"),
    "bootmod3": ("Bootmod3Suite",),
    "mgflasher": ("MgFlasher",),
    "hybriddeck": ("HybridDeck",),
    "xdrive": ("XDriveControl",),
    "beamer": ("BEAMer",),
    "road-jet": ("RoadJet",),
    "launchdeck": ("LaunchDeck",),
    "warmdeck": ("WarmDeck",),
    "appearance": ("DeckAppearance",),
    "sportdeck": ("SportDeck",),
    "dpfdeck": ("DPFDeck",),
    "wired-carplay": ("WiredCarPlay",),
}
GEOMETRY = re.compile(rb'(<property id=")(9|10|20|21)(" value=")(-?\d+)(")')
COMPACT_PANELS = ((800, 480), (960, 480))


def content_width(width, height):
    # Measured by Andreas Boehm in idrive6-layout-preview and reported in ID6 issue #113.
    return 540 * width // height - 180


def compact_xml(data, factor, *, horizontal_only=False, preview_only=False):
    if b'text="SportDeck"' in data:
        root = ET.fromstring(data)
        for options in root.findall(".//hmiState[@id='100']/optionComponents"):
            for button in list(options):
                if button.get("action") in {"160", "161"}:
                    options.remove(button)
        # The runtime positions the saved curves in wide RHMI coordinates.
        for components in root.findall(".//hmiState[@id='100']/components"):
            for button in list(components):
                if button.tag == "button" and button.get("action") in {"160", "161"}:
                    components.remove(button)
        saved = root.find(".//hmiState[@id='111']")
        if saved is not None:
            for node in list(saved):
                saved.remove(node)
            label = ET.SubElement(ET.SubElement(saved, "components"), "label", id="4182",
                                  text="Recording and saved RPM curves require a wide display.")
            properties = ET.SubElement(label, "properties")
            for key, value in ((20, 20), (21, 100), (9, 1200), (10, 80)):
                ET.SubElement(properties, "property", id=str(key), value=str(value))
        data = ET.tostring(root, encoding="utf-8", xml_declaration=True)
    parts = re.split(rb'(<hmiState\b[^>]*\bid="64800"[^>]*>.*?</hmiState>)', data, flags=re.S)
    output = []
    for index, part in enumerate(parts):
        preview = index % 2 != 0
        if preview_only and not preview:
            output.append(part)
            continue

        def scale(match):
            coordinate = match[2]
            original = int(match[4])
            if horizontal_only and not preview and coordinate in {b"10", b"21"}:
                return match[0]
            value = round(original * factor)
            if coordinate in {b"9", b"10"}:
                value = max(1, value)
            elif preview and coordinate == b"21":
                value = original + (PREVIEW_SIZE[1] - round(PREVIEW_SIZE[1] * factor)) // 2
            return match[1] + coordinate + match[3] + str(value).encode() + match[5]

        output.append(GEOMETRY.sub(scale, part))
    return b"".join(output)


def check_bounds(data, right, app):
    root = ET.fromstring(data)
    for component in root.findall(".//hmiState/components/*"):
        values = {prop.get("id"): int(prop.get("value"))
                  for prop in component.findall("./properties/property")
                  if (prop.get("value") or "").lstrip("-").isdigit()}
        if "9" in values and values.get("20", 0) + values["9"] > right:
            raise ValueError(f"{app}: component {component.get('id')} exceeds {right} units")
        if "10" in values and values.get("21", 0) + values["10"] > 477:
            raise ValueError(f"{app}: component {component.get('id')} exceeds 477 units")


def compact_images(data, factor, *, preview_only=False):
    output = BytesIO()
    with ZipFile(BytesIO(data)) as source, ZipFile(output, "w", ZIP_DEFLATED) as target:
        for name in source.namelist():
            raw = source.read(name)
            if preview_only and name != "64802.png":
                target.writestr(ZipInfo(name), raw, compress_type=ZIP_DEFLATED)
                continue
            with Image.open(BytesIO(raw)) as image:
                size = tuple(max(1, round(length * factor)) for length in image.size)
                if size != image.size:
                    converted = BytesIO()
                    image.convert("RGBA").resize(size, Image.Resampling.LANCZOS).save(converted, format="PNG")
                    raw = converted.getvalue()
            target.writestr(ZipInfo(name), raw, compress_type=ZIP_DEFLATED)
    return output.getvalue()


def candidate_apps(path, repo):
    """Validate the complete candidate before overriding any installer payload."""
    sys.path.insert(0, str(repo / "source/tools"))
    import package_n57
    package_n57.verify_zip(path)
    with ZipFile(path) as archive:
        result = {}
        for name in archive.namelist():
            parts = Path(name).parts
            if len(parts) == 4 and parts[1] in ("core", "optional") and parts[3] != "SHA256SUMS":
                result.setdefault(parts[2], {})[parts[3]] = archive.read(name)
    return result


def compact_entry_archive(data, width=800, height=480):
    compact_width = content_width(width, height)
    factor = Fraction(compact_width, content_width(1280, 480))
    output = BytesIO()
    with tarfile.open(fileobj=BytesIO(data)) as source:
        members = source.getmembers()
        files = {member.name: source.extractfile(member).read() for member in members if member.isfile()}
        checksum = next(name for name in files if name.endswith("/MD5SUMS"))
        root = checksum.split("/", 1)[0] + "/"
        entries = [line.split("  ", 1) for line in files[checksum].decode().splitlines()]
        for digest, path in entries:
            if md5(files[root + path]).hexdigest() != digest:
                raise ValueError(f"EntryNav2 member checksum mismatch: {root + path}")
        for name, member in files.items():
            if "/Plugins/" not in name:
                continue
            if name.endswith(".xml"):
                files[name] = compact_xml(member, factor)
                check_bounds(files[name], compact_width, name)
            elif name.endswith("_ALL_Images.zip"):
                files[name] = compact_images(member, factor)
        files[checksum] = "".join(f"{md5(files[root + path]).hexdigest()}  {path}\n"
                                 for _, path in entries).encode()
        with tarfile.open(fileobj=output, mode="w", format=tarfile.USTAR_FORMAT) as target:
            for member in members:
                if member.isfile():
                    contents = files[member.name]
                    member.size = len(contents)
                    target.addfile(member, BytesIO(contents))
                else:
                    target.addfile(member)
    return output.getvalue()


def stage(repo, qnx_fileops, installer, candidate=None, fullscreen=None, entrynav=None):
    overrides = candidate_apps(candidate, repo) if candidate else {}
    payload = installer / "payload"
    layouts = payload / "layouts"
    # Retire the old build-only payload; saved measurements live outside Plugins.
    stale = payload / "PowerDeck"
    if stale.exists():
        shutil.rmtree(stale)
    if layouts.exists():
        shutil.rmtree(layouts)
    for group, apps in GROUPS.items():
        package = repo / "packages" / f"{group}.zip"
        if package.is_file():
            archive = ZipFile(package)
            sums = {name: digest for digest, name in
                    (row.split("  ", 1) for row in archive.read("SHA256SUMS").decode().splitlines())}
        else:
            archive, sums = None, {}
        try:
            for app in apps:
                if app in overrides:
                    files = overrides[app]
                elif archive:
                    files = {Path(name).name: archive.read(name) for name in archive.namelist()
                             if name.startswith(app + "/") and len(Path(name).parts) == 2 and not name.endswith("/")}
                    for name, data in files.items():
                        if sha256(data).hexdigest() != sums[app + "/" + name]:
                            raise ValueError(f"Checksum mismatch for {app}/{name}")
                else:
                    raise ValueError(f"Build {group}.zip or provide an N57 candidate before staging {app}")
                if app == "SportDeck" and "boostdeck-collector-qnx" not in files:
                    files["boostdeck-collector-qnx"] = (payload / "BoostDeck/boostdeck-collector-qnx").read_bytes()
                directory = payload / app
                if directory.exists():
                    shutil.rmtree(directory)
                directory.mkdir(parents=True)
                for name, data in files.items():
                    (directory / name).write_bytes(data)
                if app == "WiredCarPlay":
                    continue
                preview_directory(directory)
                xml = directory / f"{app}.xml"
                image = directory / f"{app}_ALL_Images.zip"
                source = xml.read_bytes()
                check_bounds(source, content_width(1440, 540), app)
                for panel in COMPACT_PANELS:
                    width = content_width(*panel)
                    factor = Fraction(width, content_width(1440, 540))
                    target = layouts / f"{panel[0]}x{panel[1]}"
                    target.mkdir(parents=True, exist_ok=True)
                    fixed_controls = app == 'DeckAppearance'
                    scaled = compact_xml(source, factor, preview_only=fixed_controls)
                    check_bounds(scaled, width, app)
                    (target / xml.name).write_bytes(scaled)
                    if image.is_file():
                        resized = compact_images(image.read_bytes(), factor, preview_only=fixed_controls)
                        (target / image.name).write_bytes(resized)
        finally:
            if archive:
                archive.close()
    if fullscreen:
        for directory in fullscreen.glob("ID6*"):
            if not directory.is_dir() or not (directory / f"{directory.name}.manifest").is_file():
                raise ValueError(f"Invalid full-screen plugin folder: {directory}")
            app = directory.name
            shutil.copytree(directory, payload / app, dirs_exist_ok=True)
            directory = payload / app
            if app == "ID6FullSportDeck":
                shutil.copyfile(payload / "SportDeck/boostdeck-collector-qnx",
                                directory / "boostdeck-collector-qnx")
            if app == "ID6FullDeckAppearance":
                for worker in ("deck-snow-qnx", "deck-accent-qnx"):
                    shutil.copyfile(payload / "DeckAppearance" / worker, directory / worker)
                # Preserve visible swatches if the native layout is used as a fallback.
                header = (repo / "source/native/src/common/deck_accent.h").read_text()
                xml = directory / f"{app}.xml"
                layout, _ = add_appearance_swatches(xml.read_bytes(), accent_colors(header))
                xml.write_bytes(layout)
                shutil.copyfile(payload / "DeckAppearance" / "DeckAppearance_ALL_Images.zip",
                                directory / f"{app}_ALL_Images.zip")
            preview_directory(directory)
            xml = directory / f"{app}.xml"
            source = xml.read_bytes()
            base_width = content_width(1280, 480)
            check_bounds(source, base_width, app)
            for width, height in COMPACT_PANELS:
                compact_width = content_width(width, height)
                target = layouts / f"{width}x{height}"
                target.mkdir(parents=True, exist_ok=True)
                factor = Fraction(compact_width, base_width)
                scaled = compact_xml(source, factor, horizontal_only=True)
                check_bounds(scaled, compact_width, app)
                (target / xml.name).write_bytes(scaled)
                image = directory / f"{app}_ALL_Images.zip"
                if image.is_file():
                    resized = compact_images(image.read_bytes(), factor, preview_only=True)
                    (target / image.name).write_bytes(resized)
    if entrynav:
        digests = json.loads((entrynav / "SHA256.json").read_text())
        out = payload / "entrynav"
        out.mkdir(exist_ok=True)
        compact = out / "800x480"
        compact.mkdir(exist_ok=True)
        compact_digests = {}
        for name, digest in digests.items():
            if not re.fullmatch(r"[a-z0-9-]+-[0-9]+\.[0-9]+\.[0-9]+(?:-(?:beta|test)\.[0-9]+)?-armhf\.tar", name):
                raise ValueError(f"Unexpected EntryNav2 archive: {name}")
            data = (entrynav / name).read_bytes()
            if sha256(data).hexdigest() != digest:
                raise ValueError(f"EntryNav2 checksum mismatch: {name}")
            (out / name).write_bytes(data)
            if "-test." in name:
                small = compact_entry_archive(data)
                (compact / name).write_bytes(small)
                compact_digests[name] = sha256(small).hexdigest()
        (compact / "SHA256.json").write_text(json.dumps(compact_digests, indent=2) + "\n")
        shutil.copyfile(entrynav / "SHA256.json", out / "SHA256.json")
        profiles = entrynav / "profiles.json"
        if profiles.is_file():
            shutil.copyfile(profiles, out / "profiles.json")
    (payload / "tools").mkdir(exist_ok=True)
    shutil.copyfile(qnx_fileops, payload / "tools/gaugedeck-fileops")
    (installer / "native").mkdir(exist_ok=True)
    shutil.copyfile(repo / "source/native/fileops.c", installer / "native/fileops.c")
    shutil.copyfile(repo / "source/docs/installer-profiles.json", installer / "installer-profiles.json")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("repo", type=Path)
    parser.add_argument("qnx_fileops", type=Path)
    parser.add_argument("--candidate", type=Path, help="verified N57 bundle to overlay on upstream apps")
    parser.add_argument("--fullscreen", type=Path, help="Full-screen bundle to stage for all supported panels")
    parser.add_argument("--entrynav", type=Path, help="Verified EntryNav2 archives and SHA256.json")
    args = parser.parse_args()
    stage(args.repo, args.qnx_fileops, Path(__file__).resolve().parent,
          candidate=args.candidate, fullscreen=args.fullscreen, entrynav=args.entrynav)
