"""Generate BoostDeck settings, dashboard XML, and circular dial resources."""
import argparse
from io import BytesIO
import math
from pathlib import Path
import re
import xml.etree.ElementTree as ET
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from make_bars import COLORS, STEPS, bar_frame

ROOT = Path(__file__).resolve().parents[1] / "native"
XML = ROOT / "manifests/BoostDeck.xml"
SIGNALS = re.findall(r'^SIGNAL\(\w+, "([^"]+)"',
                     (ROOT / "src/common/boost_signals.def").read_text(), re.M)
SLOTS = 9
BACKGROUND = 56300
BAR_EMPTY = 55000
VERTICAL_EMPTY = 58000
VERTICAL_STEPS = 20
ALERT_BACKGROUND = 56999
TRANSPARENT = 57000
DIAL_FIRST = 57001
DIAL_STEPS = 12
DIAL_SIZE = 96
WIDTH, HEIGHT = 1172, 400
SETTINGS = (
    ("Pressure", 3), ("Speed", 2), ("Temperature", 2), ("Gauge style", 2),
    ("Alert mode", 2), ("Coolant high", 10), ("Oil temp high", 10),
    ("Oil pressure low", 6),
    ("Diesel rail display scale", 4),
)


def tile(i):
    return (258 * (i // 2), 208 * (i % 2)) if i < 8 else (1032, 0)


def placed(parent, tag, identifier, model, x, y, w, h):
    node = ET.SubElement(parent, tag, id=str(identifier), model=str(model))
    props = ET.SubElement(node, "properties")
    for prop, value in ((20, x + 24), (21, y + 13), (9, w), (10, h)):
        ET.SubElement(props, "property", id=str(prop), value=str(value))
    if tag == "image":
        for prop, value in ((2, "false"), (3, "true")):
            ET.SubElement(props, "property", id=str(prop), value=value)


def button(parent, identifier, action, text="", model=None):
    node = ET.SubElement(parent, "button", id=str(identifier), action=str(action), text=text)
    if model is not None:
        node.set("model", str(model))


def radio_model(models, identifier):
    ET.SubElement(models, "raBoolModel", id=str(identifier))


def radio(parent, identifier, action, selected, text="", text_model=None):
    node = ET.SubElement(parent, "radiobutton", id=str(identifier), action=str(action),
                         model=str(selected), text=text)
    if text_model is not None:
        node.set("textModel", str(text_model))


def goto(actions, number, target):
    ET.SubElement(actions, "hmiAction", id=str(number), target=str(target))


def choose(actions, number, callback, return_action, target):
    group = ET.SubElement(ET.SubElement(actions, "combinedAction", id=str(number)), "actions")
    ET.SubElement(group, "raAction", id=str(callback))
    goto(group, return_action, target)


def page(states, identifier, parent, title):
    state = ET.SubElement(states, "hmiState", id=str(identifier), parentId=str(parent), text=title)
    return ET.SubElement(state, "components")


def richtext(models, identifier):
    ET.SubElement(models, "raDataModel", id=str(identifier), modelType="Richtext")


def image_model(models, identifier, initial):
    ET.SubElement(models, "imageIdModel", id=str(identifier), imageId=str(initial))


def update_xml():
    tree = ET.parse(XML)
    app = tree.find("pluginApp")
    actions, models, states = (app.find(name) for name in ("actions", "models", "hmiStates"))
    actions.clear()
    models.clear()
    states.clear()
    goto(actions, 10, 100)
    gauges = ET.SubElement(states, "hmiState", id="100", text="BoostDeck")
    opts = ET.SubElement(gauges, "optionComponents")
    goto(actions, 520, 520)
    button(opts, 33, 520, "BoostDeck settings")
    components = ET.SubElement(gauges, "components")
    image_model(models, 69, BACKGROUND)
    placed(components, "image", 209, 69, 0, 0, WIDTH, HEIGHT)
    image_model(models, 68, TRANSPARENT)
    richtext(models, 119)
    placed(components, "image", 208, 68, 0, 421, WIDTH, 43)
    placed(components, "label", 218, 119, 14, 421, WIDTH - 28, 43)

    settings = page(states, 520, 100, "BoostDeck settings")
    ET.SubElement(actions, "raAction", id="5750")
    richtext(models, 1880)
    button(settings, 1880, 5750, model=1880)
    richtext(models, 118)
    error = ET.SubElement(settings, "label", id="118", model="118")
    ET.SubElement(ET.SubElement(error, "properties"), "property", id="3", value="false")
    for row, (name, count) in enumerate(SETTINGS):
        target = 521 + row
        goto(actions, target, target)
        richtext(models, 120 + row)
        button(settings, 120 + row, target, model=120 + row)
        options = page(states, target, 520, name)
        for option in range(count):
            offset = row * 20 + option
            richtext(models, 700 + offset)
            radio_model(models, 5000 + offset)
            choose(actions, 2000 + offset, 2400 + offset, 2800 + offset, 520)
            radio(options, 700 + offset, 2000 + offset, 5000 + offset,
                  text_model=700 + offset)
    for model, target, title in ((360, 501, "Engine profile"),
                                  (None, 500, "Configure gauges")):
        goto(actions, target, target)
        if model is not None:
            richtext(models, model)
        button(settings, 550 + target, target, "" if model else title, model)
    profile = page(states, 501, 520, "Engine profile")
    for i, caption in enumerate(("Gasoline", "Diesel / pinned N57")):
        radio_model(models, 5210 + i)
        choose(actions, 2210 + i, 502 + i, 3010 + i, 520)
        radio(profile, 591 + i, 2210 + i, 5210 + i, caption)
    for i, caption in enumerate(("Hide emissions gauges", "Show emissions gauges")):
        radio_model(models, 5212 + i)
        choose(actions, 2212 + i, 504 + i, 3012 + i, 520)
        radio(profile, 593 + i, 2212 + i, 5212 + i, caption)
    config = page(states, 500, 520, "Configure gauges")
    richtext(models, 380)
    for signal in range(len(SIGNALS)):
        radio_model(models, 5300 + signal)
        choose(actions, 3500 + signal, 600 + signal, 4500 + signal, 500)
    for i in range(SLOTS):
        x, y = tile(i)
        for model in (300 + i, 340 + i, 370 + i):
            richtext(models, model)
        image_model(models, 320 + i, BAR_EMPTY if i < 8 else VERTICAL_EMPTY)
        image_model(models, 330 + i, TRANSPARENT)
        if i < 8:
            placed(components, "label", 260+i, 370+i, x+15, y+16, 216, 40)
            placed(components, "label", 310+i, 300+i, x+15, y+55, 216, 48)
            placed(components, "image", 280+i, 320+i, x+15, y+140, 210, 15)
            placed(components, "image", 290+i, 330+i, x+67, y+94, DIAL_SIZE, DIAL_SIZE)
        else:
            placed(components, "label", 260+i, 370+i, x+10, y+10, 120, 46)
            placed(components, "image", 280+i, 320+i, x+50, y+58, 40, 250)
            placed(components, "image", 290+i, 330+i, x+22, y+128, DIAL_SIZE, DIAL_SIZE)
            placed(components, "label", 310+i, 300+i, x+24, y+322, 112, 36)
            placed(components, "label", 319, 380, x+24, y+360, 112, 40)
        target = 510 + i
        goto(actions, target, target)
        button(config, 540 + i, target, model=340+i)
        options = page(states, target, 500, f"Gauge {i+1}")
        for j, caption in enumerate(SIGNALS):
            radio(options, 3500 + i*64+j, 3500+j, 5300+j, caption)
    ET.indent(tree, space="  ")
    tree.write(XML, encoding="utf-8", xml_declaration=True)


def update_images(source, dest):
    from PIL import Image, ImageDraw
    with ZipFile(source) as original, ZipFile(dest, "w", ZIP_DEFLATED) as updated:
        background_name = f"{BACKGROUND}.png"
        background = Image.open(BytesIO(original.read(background_name))).convert("RGBA")
        if background.size != (WIDTH, HEIGHT):
            raise ValueError(f"Unexpected BoostDeck background size: {background.size}")
        draw = ImageDraw.Draw(background)
        for i in range(SLOTS):
            x, y = tile(i)
            right = 232 if i < 8 else 132
            draw.rectangle((x+8, y+13, x+right, y+51), fill=background.getpixel((x+24,y+65)))
        bitmap = BytesIO()
        background.save(bitmap, format="PNG", optimize=True)
        for entry in original.infolist():
            if entry.filename.endswith(".png") and entry.filename[:-4].isdigit():
                identifier = int(entry.filename[:-4])
                if BAR_EMPTY <= identifier < BACKGROUND or identifier >= ALERT_BACKGROUND:
                    continue
            updated.writestr(entry, bitmap.getvalue() if entry.filename == background_name else original.read(entry))

        def write(identifier, image):
            bitmap = BytesIO()
            image.save(bitmap, format="PNG", optimize=True)
            updated.writestr(ZipInfo(f"{identifier}.png"), bitmap.getvalue(), ZIP_DEFLATED)

        for first, steps, size in ((BAR_EMPTY, STEPS, (240, 12)),
                                   (VERTICAL_EMPTY, VERTICAL_STEPS, (40, 250))):
            for palette, color in enumerate(COLORS):
                for step in range(1 if palette else 0, steps + 1):
                    write(first + palette * steps + step,
                          bar_frame(step, color, size, steps, vertical=first == VERTICAL_EMPTY))

        warning = Image.new("RGBA", (WIDTH, 43))
        ImageDraw.Draw(warning).rounded_rectangle((0, 0, WIDTH-1, 42), radius=8, fill="#74252a")
        write(ALERT_BACKGROUND, warning)
        write(TRANSPARENT, Image.new("RGBA", (1, 1)))

        scale = 3
        face = Image.new("RGBA", (DIAL_SIZE * scale, DIAL_SIZE * scale))
        bounds = tuple(v * scale for v in (7, 7, 89, 89))
        draw = ImageDraw.Draw(face)
        draw.ellipse(bounds, fill="#15191e")
        draw.arc(bounds, 135, 405, fill="#4c555e", width=5 * scale)

        def point(angle, radius):
            radians = math.radians(angle)
            return tuple(round((48 + radius * v) * scale) for v in (math.cos(radians), math.sin(radians)))

        for tick in range(9):
            angle = 135 + 270 * tick / 8
            draw.line((point(angle, 30 if tick % 2 == 0 else 33), point(angle, 35)),
                      fill="#a8afb6", width=scale)
        def write_dial(identifier, image):
            small = image.resize((DIAL_SIZE, DIAL_SIZE), Image.Resampling.LANCZOS)
            write(identifier, small.quantize(colors=40, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.NONE))
        write_dial(DIAL_FIRST, face)
        for palette, color in enumerate(COLORS):
            for step in range(DIAL_STEPS + 1):
                image = face.copy()
                draw = ImageDraw.Draw(image)
                angle = 135 + 270 * step / DIAL_STEPS
                if step:
                    draw.arc(bounds, 135, angle, fill=color, width=5 * scale)
                draw.polygon([point(angle + 90, 2.5), point(angle, 32), point(angle - 90, 2.5)], fill="#f2f4f6")
                draw.ellipse(tuple(v * scale for v in (44,44,52,52)), fill=color)
                write_dial(DIAL_FIRST + 1 + palette * (DIAL_STEPS + 1) + step, image)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--images", type=Path)
    parser.add_argument("--images-out", type=Path)
    args = parser.parse_args()
    if bool(args.images) != bool(args.images_out) or (args.images and args.images == args.images_out):
        parser.error("provide distinct --images and --images-out paths")
    update_xml()
    if args.images:
        update_images(args.images, args.images_out)
        if args.images_out.stat().st_size>850_000:
            args.images_out.unlink()
            raise ValueError("Keep the BoostDeck image archive below 850 kB")
