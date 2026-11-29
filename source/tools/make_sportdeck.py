"""Generate the SportDeck RHMI XML layout and BMW M OEM artwork archive."""
from io import BytesIO
import math
from pathlib import Path
from xml.etree import ElementTree as ET
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from PIL import Image, ImageChops, ImageDraw, ImageFilter

from make_bars import add_props

PLUGIN = Path(__file__).resolve().parents[1] / "native" / "manifests"

# Image ID ranges (non-overlapping with BoostDeck 55xxx/56xxx, ShiftDeck 57xxx, WarmDeck 58xxx)
IMG_BG = 59000
IMG_BAR_FIRST = 59100      # 33 frames (0..32)
IMG_LBRACKET_FIRST = 59200 # 33 frames (0..32)
IMG_RBRACKET_FIRST = 59300 # 33 frames (0..32)
IMG_GFORCE_FIRST = 59400   # 81 frames (9x9 quantized 2D grid)

BAR_STEPS = 32
BRACKET_STEPS = 32
G_GRID = 9

HP_SCALES = (240, 320, 360, 480, 600, 800)
NM_SCALES = (350, 450, 500, 650, 800, 1000)

ID6_ORANGE = (242, 76, 26)
ID6_RED = (214, 28, 24)
SILVER = (198, 206, 218)


def lerp(c1, c2, t):
    t = max(0.0, min(1.0, t))
    return tuple(int(c1[i] + (c2[i] - c1[i]) * t) for i in range(3))


def add_glow(base, fn, blur=6, keep_sharp=True):
    layer = Image.new("RGBA", base.size, (0, 0, 0, 0))
    fn(ImageDraw.Draw(layer))
    base.alpha_composite(layer.filter(ImageFilter.GaussianBlur(blur)))
    if keep_sharp:
        base.alpha_composite(layer)


def draw_smoked_panel(img, x1, y1, x2, y2, fade_right=True, radius=12):
    pw, ph = x2 - x1, y2 - y1
    panel = Image.new("RGBA", (pw, ph), (0, 0, 0, 0))
    pd = ImageDraw.Draw(panel)
    pd.rounded_rectangle(
        [(0, 0), (pw - 1, ph - 1)],
        radius=radius,
        fill=(20, 23, 29, 230),
        outline=(138, 146, 160, 195),
        width=2,
    )
    mask = Image.new("L", (pw, ph), 255)
    md = ImageDraw.Draw(mask)
    for x in range(pw):
        t = x / max(1, pw - 1)
        if fade_right:
            a = 255 if t < 0.45 else int(255 * ((1.0 - (t - 0.45) / 0.55) ** 1.7))
        else:
            a = 255 if t > 0.55 else int(255 * ((t / 0.55) ** 1.7))
        md.line([(x, 0), (x, ph)], fill=max(0, min(255, a)))
    r_ch, g_ch, b_ch, a_ch = panel.split()
    panel = Image.merge("RGBA", (r_ch, g_ch, b_ch, ImageChops.multiply(a_ch, mask)))
    img.alpha_composite(panel, (x1, y1))


def draw_static_bracket(img, ox, oy, side, w=136, h=376):
    layer = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    draw = ImageDraw.Draw(layer)
    steps = 90
    rail_w = 26.0
    outer_pts, inner_pts = [], []
    for i in range(steps + 1):
        t = i / steps
        xo, y = bracket_pt(side, t, w, h)
        outer_pts.append((xo, y))
        inner_pts.append((xo - side * rail_w, y))
    draw.polygon(outer_pts + list(reversed(inner_pts)), fill=(16, 18, 24, 235))
    for i in range(0, steps + 1, 2):
        xo, y = bracket_pt(side, i / steps, w, h)
        is_maj = i % 10 == 0
        tl = 9 if is_maj else 5
        col = (210, 216, 226, 200) if is_maj else (110, 118, 132, 130)
        draw.line([(xo - side * 2, y), (xo - side * (2 + tl), y)], fill=col, width=1)
    for i in range(steps):
        sheen = 0.45 + 0.55 * math.sin((i / steps) * math.pi)
        c = int(110 + 135 * sheen)
        draw.line([outer_pts[i], outer_pts[i + 1]], fill=(c, c + 4, c + 10, 250), width=3)
    img.alpha_composite(layer, (ox, oy))


def render_background():
    w, h = 1160, 428
    img = Image.new("RGBA", (w, h), (3, 4, 6, 255))

    def aura(d):
        d.ellipse([(370, 40), (790, 388)], fill=(195, 34, 18, 24))
        d.ellipse([(840, 90), (1120, 330)], fill=(180, 42, 22, 12))

    add_glow(img, aura, blur=42, keep_sharp=False)
    draw_smoked_panel(img, 8, 12, 354, 416, fade_right=True)
    draw_smoked_panel(img, 806, 12, 1152, 416, fade_right=False)

    # Static opposing BMW M brackets (chrome rails + dark tracks + ticks)
    draw_static_bracket(img, 358, 26, -1)
    draw_static_bracket(img, 656, 26, +1)

    draw = ImageDraw.Draw(img)

    # Static G-Force radar rings & crosshairs centered at (976, 186) in bg coords
    gcx, gcy = 976, 186
    for r in (106, 70, 35):
        draw.ellipse([(gcx - r, gcy - r), (gcx + r, gcy + r)], outline=(96, 104, 118, 185), width=1)
    draw.line([(gcx - 112, gcy), (gcx + 112, gcy)], fill=(72, 80, 94, 165), width=1)
    draw.line([(gcx, gcy - 112), (gcx, gcy + 112)], fill=(72, 80, 94, 165), width=1)

    # Understated BMW M tri-color icon at top center
    mx, my = 562, 18
    draw.polygon([(mx, my), (mx + 11, my), (mx + 4, my + 20), (mx - 7, my + 20)], fill=(0, 154, 218, 255))
    draw.polygon([(mx + 12, my), (mx + 23, my), (mx + 16, my + 20), (mx + 5, my + 20)], fill=(24, 46, 134, 255))
    draw.polygon([(mx + 24, my), (mx + 35, my), (mx + 28, my + 20), (mx + 17, my + 20)], fill=(226, 32, 36, 255))

    # Tapered silver center divider between Power & Torque
    for x in range(478, 682, 2):
        t = (x - 478) / 204.0
        a = int(195 * math.sin(t * math.pi))
        draw.line([(x, 210), (x + 2, 210)], fill=(185, 194, 210, a), width=1)

    return img


def render_bar(step):
    w, h = 280, 12
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    draw = ImageDraw.Draw(img)
    draw.rounded_rectangle([(0, 2), (w - 1, h - 3)], radius=4, fill=(28, 32, 40, 235))
    if step > 0:
        fw = max(6, round(w * step / BAR_STEPS))

        def glow_bar(d):
            segs = max(4, fw // 6)
            for i in range(segs):
                t0 = i / segs
                t1 = (i + 1.2) / segs
                col = lerp(ID6_RED, ID6_ORANGE, t0)
                d.rectangle([(int(fw * t0), 2), (int(fw * t1), h - 3)], fill=col + (245,))
            d.rectangle([(max(0, fw - 3), 0), (min(w - 1, fw), h - 1)], fill=(255, 246, 240, 255))

        add_glow(img, glow_bar, blur=2)
    return img


def bracket_pt(side, t, w, h):
    y_bot, y_top = h - 14.0, 14.0
    y = y_bot - t * (y_bot - y_top)
    d = abs(t - 0.5)
    elbow = max(0.0, 1.0 - (d / 0.5) ** 1.15)
    apex_smooth = math.exp(-((t - 0.5) / 0.14) ** 2) * 0.08
    bulge = 82.0 * (elbow - apex_smooth)
    x_base = (w - 34.0) if side == -1 else 34.0
    return x_base + side * bulge, y


def render_bracket(side, step):
    w, h = 136, 376
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    if step <= 0:
        return img
    steps = 90
    rail_w = 26.0
    outer_pts, inner_pts = [], []
    for i in range(steps + 1):
        t = i / steps
        xo, y = bracket_pt(side, t, w, h)
        outer_pts.append((xo, y))
        inner_pts.append((xo - side * rail_w, y))

    frac = step / float(BRACKET_STEPS)
    active_n = max(2, int(steps * frac))

    def backlit(d):
        for i in range(active_n):
            t0 = i / steps
            col = lerp(ID6_RED, ID6_ORANGE, math.sin(t0 * math.pi))
            d.polygon([outer_pts[i], outer_pts[i + 1], inner_pts[i + 1], inner_pts[i]], fill=col + (180,))
        d.line(outer_pts[: active_n + 1], fill=(255, 118, 62, 235), width=3)

    add_glow(img, backlit, blur=4)

    def needle(d):
        p0, p1 = outer_pts[active_n], inner_pts[active_n]
        d.line([(p0[0] + side * 3, p0[1]), (p1[0] - side * 6, p1[1])], fill=(255, 250, 246, 255), width=3)

    add_glow(img, needle, blur=2)
    return img


def render_gforce_frame(gx_idx, gy_idx):
    size = 236
    cx = cy = size // 2
    img = Image.new("RGBA", (size, size), (0, 0, 0, 0))

    # Map 0..8 -> -1.2G..+1.2G clamped inside outer circle (r=106)
    nx = (gx_idx - (G_GRID // 2)) / float(G_GRID // 2)
    ny = (gy_idx - (G_GRID // 2)) / float(G_GRID // 2)
    mag = math.hypot(nx, ny)
    if mag > 1.0:
        nx /= mag
        ny /= mag
    px = cx + int(nx * 90)
    py = cy + int(ny * 90)

    def dot(d):
        dx, dy = px - cx, py - cy
        dist = math.hypot(dx, dy)
        if dist > 4:
            ux, uy = -dy / dist, dx / dist
            d.polygon(
                [(cx, cy), (px + ux * 8, py + uy * 8), (px - ux * 8, py - uy * 8)],
                fill=(235, 62, 24, 95),
            )
        d.ellipse([(px - 9, py - 9), (px + 9, py + 9)], fill=(255, 84, 30, 255))
        d.ellipse([(px - 4, py - 4), (px + 4, py + 4)], fill=(255, 198, 150, 255))

    add_glow(img, dot, blur=4)
    return img


def build_xml():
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
    for mid in range(50, 60):
        ET.SubElement(models, "raDataModel", id=str(mid), modelType="Richtext")
    ET.SubElement(models, "raDataModel", id="110", modelType="Richtext")
    ET.SubElement(models, "imageIdModel", id="60", imageId=str(IMG_BG))
    for mid in range(61, 65):
        ET.SubElement(models, "imageIdModel", id=str(mid), imageId=str(IMG_BAR_FIRST))
    ET.SubElement(models, "imageIdModel", id="65", imageId=str(IMG_LBRACKET_FIRST))
    ET.SubElement(models, "imageIdModel", id="66", imageId=str(IMG_RBRACKET_FIRST))
    ET.SubElement(models, "imageIdModel", id="67", imageId=str(IMG_GFORCE_FIRST + 40))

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

    # Background canvas (matches WarmDeck 1160x428 OEM viewport)
    place("image", 200, 60, (20, 14, 1160, 428))

    # Left panel: 4 clean tick-free vitals bars + generously sized labels
    left_names = ("OIL TEMP", "BOOST", "OIL PRESS", "COOLANT")
    for i, name in enumerate(left_names):
        y = 52 + i * 88
        place("label", 120 + i, None, (34, y, 186, 36), name)
        place("label", 155 + i, 55 + i, (222, y, 158, 36))
        place("image", 201 + i, 61 + i, (34, y + 40, 280, 12))

    # Center: Opposing BMW M Large Brackets + Power / Torque / RPM readouts
    place("image", 205, 65, (378, 40, 136, 376))
    place("image", 206, 66, (676, 40, 136, 376))
    place("label", 152, 52, (400, 30, 100, 32))        # Power max scale label
    place("label", 153, 53, (704, 30, 100, 32))        # Torque max scale label
    place("label", 150, 50, (544, 100, 140, 72))       # Power value
    place("label", 130, None, (568, 174, 80, 34), "HP")
    place("label", 151, 51, (544, 234, 140, 72))       # Torque value
    place("label", 131, None, (568, 308, 80, 34), "Nm")
    place("label", 154, 54, (518, 382, 188, 36))       # RPM

    # Right panel: 2D G-Force radar + bottom numeric strip
    place("label", 132, None, (922, 36, 190, 36), "G-FORCE")
    place("image", 207, 67, (878, 82, 236, 236))
    place("label", 159, 59, (822, 360, 356, 38))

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

    ET.indent(root, space="  ")
    ET.ElementTree(root).write(PLUGIN / "SportDeck.xml", encoding="utf-8", xml_declaration=True)


def build_images():
    with ZipFile(PLUGIN / "SportDeck_ALL_Images.zip", "w", ZIP_DEFLATED) as archive:
        def save(identifier, im, quantize_colors=0):
            if quantize_colors > 0:
                im = im.quantize(colors=quantize_colors, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.NONE).convert("RGBA")
            buf = BytesIO()
            im.save(buf, format="PNG", optimize=True)
            archive.writestr(ZipInfo(f"{identifier}.png"), buf.getvalue(), ZIP_DEFLATED)

        save(IMG_BG, render_background())
        for step in range(BAR_STEPS + 1):
            save(IMG_BAR_FIRST + step, render_bar(step), 32)
        for step in range(BRACKET_STEPS + 1):
            save(IMG_LBRACKET_FIRST + step, render_bracket(-1, step), 32)
            save(IMG_RBRACKET_FIRST + step, render_bracket(+1, step), 32)
        for gy in range(G_GRID):
            for gx in range(G_GRID):
                save(IMG_GFORCE_FIRST + gy * G_GRID + gx, render_gforce_frame(gx, gy), 32)


def main():
    build_xml()
    build_images()
    print("Generated SportDeck.xml and SportDeck_ALL_Images.zip")


if __name__ == "__main__":
    main()
