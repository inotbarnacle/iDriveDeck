"""Generate the SportDeck RHMI dashboard and its instrument artwork."""
from io import BytesIO
import math
from pathlib import Path
from xml.etree import ElementTree as ET
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from PIL import Image, ImageDraw

from make_bars import add_props

PLUGIN = Path(__file__).resolve().parents[1] / "native" / "manifests"

# Image ID ranges (non-overlapping with BoostDeck 55xxx/56xxx, ShiftDeck 57xxx, WarmDeck 58xxx)
IMG_BG = 59000
IMG_BAR_FIRST = 59100      # 33 frames (0..32)
IMG_POWER_BAR_FIRST = 59200 # 33 frames (0..32)
IMG_TORQUE_BAR_FIRST = 59300 # 33 frames (0..32)
IMG_GFORCE_FIRST = 59400   # 81 frames (9x9 quantized 2D grid)

BAR_STEPS = 32
POWER_BAR_STEPS = 32
G_GRID = 9

HP_SCALES = (240, 320, 360, 480, 600, 800)
NM_SCALES = (350, 450, 500, 650, 800, 1000)

DASHBOARD_SIZE = (1260, 461)
RADAR_SIZE = 236
RADAR_X = 922
RADAR_Y = 59
TRACK = "#343b44"
BORDER = "#373b42"
INK = "#e2e8ee"


def render_background():
    img = Image.new("RGBA", DASHBOARD_SIZE, "#111214")
    draw = ImageDraw.Draw(img)
    for left, right in ((19, 368), (380, 808), (820, 1241)):
        draw.rounded_rectangle((left, 16, right, 443), radius=14, fill="#1b1d22",
                               outline=BORDER, width=2)
    draw.line(((404, 194), (782, 194)), fill=BORDER, width=1)
    draw.line(((404, 338), (782, 338)), fill=BORDER, width=1)
    draw.line(((846, 388), (1215, 388)), fill=BORDER, width=1)

    center_x, center_y = RADAR_X + RADAR_SIZE // 2, RADAR_Y + RADAR_SIZE // 2
    for radius in (35, 70, 105):
        draw.ellipse((center_x-radius, center_y-radius, center_x+radius, center_y+radius),
                     outline="#626e79" if radius == 105 else TRACK, width=1)
    draw.line(((center_x-110, center_y), (center_x+110, center_y)), fill=TRACK, width=1)
    draw.line(((center_x, center_y-110), (center_x, center_y+110)), fill=TRACK, width=1)
    for left, color in ((727, "#009ada"), (743, "#243986"), (759, "#e22024")):
        draw.polygon(((left+4, 44), (left+17, 44), (left+11, 62), (left-2, 62)), fill=color)
    return img


def render_bar(step, width, steps):
    height = 12
    img = Image.new("RGBA", (width, height))
    draw = ImageDraw.Draw(img)
    draw.rounded_rectangle((0, 1, width-1, height-2), radius=5, fill=TRACK)
    if step:
        extent = max(6, round(width * step / steps))
        draw.rounded_rectangle((0, 1, extent-1, height-2), radius=5, fill=INK)
    return img


def render_gforce_frame(gx_idx, gy_idx):
    size = RADAR_SIZE
    cx = cy = size // 2

    # Map 0..8 -> -1.2G..+1.2G clamped inside outer circle (r=106)
    nx = (gx_idx - (G_GRID // 2)) / float(G_GRID // 2)
    ny = (gy_idx - (G_GRID // 2)) / float(G_GRID // 2)
    mag = math.hypot(nx, ny)
    if mag > 1.0:
        nx /= mag
        ny /= mag
    px = cx + int(nx * 103)
    py = cy - int(ny * 103)

    scale = 3
    marker = Image.new("RGBA", (size * scale, size * scale))
    draw = ImageDraw.Draw(marker)
    for r, color in ((8, (246, 249, 251, 255)), (5.5, (52, 59, 68, 255))):
        draw.ellipse(tuple(round(v * scale) for v in (px-r, py-r, px+r, py+r)), fill=color)
    return marker.resize((size, size), Image.Resampling.LANCZOS)


def build_xml(output=None):
    root = ET.Element("pluginApps")
    app = ET.SubElement(
        root,
        "pluginApp",
        applicationType="VehicleInformation",
        applicationWeight="208",
        text="SportDeck",
    )
    entry = ET.SubElement(app, "entryButton", id="1", action="10")
    ET.SubElement(ET.SubElement(entry, "properties"), "property", id="23", value="2")

    actions = ET.SubElement(app, "actions")
    ET.SubElement(actions, "hmiAction", id="10", target="100")
    ET.SubElement(actions, "hmiAction", id="11", target="101")  # Power max submenu
    ET.SubElement(actions, "hmiAction", id="12", target="102")  # Torque max submenu
    for aid in range(20, 20 + len(HP_SCALES)):
        ET.SubElement(actions, "raAction", id=str(aid))
    for aid in range(30, 30 + len(NM_SCALES)):
        ET.SubElement(actions, "raAction", id=str(aid))
    ET.SubElement(actions, "raAction", id="40")  # Units Metric
    ET.SubElement(actions, "raAction", id="41")  # Units Imperial
    ET.SubElement(actions, "raAction", id="42")  # Reset Peak G

    models = ET.SubElement(app, "models")
    for mid in (*range(50, 60), 68, 69, 112):
        ET.SubElement(models, "raDataModel", id=str(mid), modelType="Richtext")
    ET.SubElement(models, "raDataModel", id="110", modelType="Richtext")
    ET.SubElement(models, "imageIdModel", id="60", imageId=str(IMG_BG))
    for mid in range(61, 65):
        ET.SubElement(models, "imageIdModel", id=str(mid), imageId=str(IMG_BAR_FIRST))
    ET.SubElement(models, "imageIdModel", id="65", imageId=str(IMG_POWER_BAR_FIRST))
    ET.SubElement(models, "imageIdModel", id="66", imageId=str(IMG_TORQUE_BAR_FIRST))
    ET.SubElement(models, "imageIdModel", id="67", imageId=str(IMG_GFORCE_FIRST + G_GRID * G_GRID))

    states = ET.SubElement(app, "hmiStates")
    main_state = ET.SubElement(states, "hmiState", id="100", text="SportDeck")
    opts = ET.SubElement(main_state, "optionComponents")
    ET.SubElement(opts, "button", id="301", action="11", text="Power max (HP)")
    ET.SubElement(opts, "button", id="302", action="12", text="Torque max (Nm)")
    ET.SubElement(opts, "button", id="303", action="40", text="Units: Metric")
    ET.SubElement(opts, "button", id="304", action="41", text="Units: Imperial")
    ET.SubElement(opts, "button", id="305", action="42", text="Reset Peak G")

    content = ET.SubElement(main_state, "components")

    def place(tag, identifier, model, geom, text=None):
        comp = ET.SubElement(content, tag, id=str(identifier))
        if model is not None:
            comp.set("model", str(model))
        if text is not None:
            comp.set("text", text)
        add_props(comp, *geom, image=(tag == "image"))

    place("image", 200, 60, (0, 0, *DASHBOARD_SIZE))

    for i, name in enumerate(("Oil temp", "Boost", "Oil press", "Coolant")):
        y = 51 + i * 91
        place("label", 120 + i, None, (43, y, 176, 40), name)
        place("label", 155 + i, 55 + i, (223, y, 133, 40))
        place("image", 201 + i, 61 + i, (43, y + 46, 292, 12))

    place("label", 130, None, (404, 37, 195, 40), "Power")
    place("label", 150, 50, (404, 78, 191, 53))
    place("label", 152, 52, (604, 93, 179, 43))
    place("image", 205, 65, (404, 157, 378, 12))
    place("label", 131, None, (404, 200, 195, 38), "Torque")
    place("label", 151, 51, (404, 239, 191, 53))
    place("label", 153, 53, (604, 254, 179, 43))
    place("image", 206, 66, (404, 311, 378, 12))
    place("label", 154, 54, (404, 364, 365, 48))

    place("label", 132, None, (845, 22, 170, 40), "G-force")
    place("image", 207, 67, (RADAR_X, RADAR_Y, RADAR_SIZE, RADAR_SIZE))
    place("label", 1160, None, (845, 301, 218, 39), "Lateral")
    place("label", 159, 59, (1094, 301, 138, 39))
    place("label", 1161, None, (845, 342, 246, 39), "Longitudinal")
    place("label", 162, 68, (1094, 342, 138, 39))
    place("label", 1163, 69, (845, 398, 340, 36))
    place("label", 164, 112, (43, 437, 1174, 24))

    # Submenu 101: Power max (HP)
    hp_state = ET.SubElement(states, "hmiState", id="101", parentId="100", text="Power max (HP)")
    hp_comp = ET.SubElement(hp_state, "components")
    ET.SubElement(hp_comp, "label", id="389", model="110")
    for idx, hp in enumerate(HP_SCALES):
        ET.SubElement(hp_comp, "button", id=str(390 + idx), action=str(20 + idx), text=f"{hp} HP")

    # Submenu 102: Torque max (Nm)
    nm_state = ET.SubElement(states, "hmiState", id="102", parentId="100", text="Torque max (Nm)")
    nm_comp = ET.SubElement(nm_state, "components")
    ET.SubElement(nm_comp, "label", id="399", model="110")
    for idx, nm in enumerate(NM_SCALES):
        ET.SubElement(nm_comp, "button", id=str(400 + idx), action=str(30 + idx), text=f"{nm} Nm")

    import power_graph_art
    power_graph_art.augment(app)
    ET.indent(root, space="  ")
    ET.ElementTree(root).write((Path(output) if output is not None else PLUGIN) / "SportDeck.xml", encoding="utf-8", xml_declaration=True)
    return root


def build_images(output=None):
    with ZipFile((Path(output) if output is not None else PLUGIN) / "SportDeck_ALL_Images.zip", "w", ZIP_DEFLATED) as archive:
        def save(identifier, im, quantize_colors=0):
            if quantize_colors > 0:
                im = im.quantize(colors=quantize_colors, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.NONE).convert("RGBA")
            buf = BytesIO()
            im.save(buf, format="PNG", optimize=True)
            archive.writestr(ZipInfo(f"{identifier}.png"), buf.getvalue(), ZIP_DEFLATED)

        save(IMG_BG, render_background())
        for step in range(BAR_STEPS + 1):
            save(IMG_BAR_FIRST + step, render_bar(step, 292, BAR_STEPS), 32)
        for step in range(POWER_BAR_STEPS + 1):
            bar = render_bar(step, 378, POWER_BAR_STEPS)
            save(IMG_POWER_BAR_FIRST + step, bar, 32)
            save(IMG_TORQUE_BAR_FIRST + step, bar, 32)
        save(IMG_GFORCE_FIRST + G_GRID * G_GRID, Image.new("RGBA", (RADAR_SIZE, RADAR_SIZE)))
        for gy in range(G_GRID):
            for gx in range(G_GRID):
                save(IMG_GFORCE_FIRST + gy * G_GRID + gx, render_gforce_frame(gx, gy), 32)
        import power_graph_art
        for identifier, bitmap in power_graph_art.bitmaps():
            save(identifier, bitmap)


def generate(output=None):
    directory = Path(output) if output is not None else PLUGIN
    directory.mkdir(parents=True, exist_ok=True)
    build_xml(directory)
    build_images(directory)


def main():
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=PLUGIN)
    generate(parser.parse_args().out)
    print("Generated SportDeck.xml and SportDeck_ALL_Images.zip")


if __name__ == "__main__":
    main()
