"""Keep native EngineCodes' four text rows and card artwork in one 400-pixel layout."""
from io import BytesIO
from pathlib import Path
from xml.etree import ElementTree as ET
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from PIL import Image, ImageDraw

NATIVE = Path(__file__).resolve().parents[1] / "native"
PLUGIN = NATIVE / "manifests"
LEFT, TOP, WIDTH, HEIGHT = 36, 4, 1120, 320
BACKGROUND, ROWS = 56700, 4
HEADER_HEIGHT = 52
ROW_TOP, ROW_PITCH, ROW_HEIGHT = 60, 64, 60
READ_RECT = (49, 344, 460, 52)


def code_rect(row):
    return LEFT + 22, TOP + ROW_TOP + row * ROW_PITCH + 3, 324, 54


def detail_rect(row):
    x, y, _, height = code_rect(row)
    return LEFT + 359, y, 732, height


def place(node, rect):
    properties = node.find("properties")
    if properties is None:
        properties = ET.SubElement(node, "properties")
    for key, value in zip((20, 21, 9, 10), rect):
        prop = properties.find(f"property[@id='{key}']")
        if prop is None:
            prop = ET.SubElement(properties, "property", id=str(key))
        prop.set("value", str(value))


def description(path):
    tree = ET.parse(path)
    content = tree.find("pluginApp/hmiStates/hmiState[@id='101']/components")
    if tree.find("pluginApp/models/imageIdModel[@id='95']") is None:
        ET.SubElement(tree.find("pluginApp/models"), "imageIdModel", id="95", imageId=str(BACKGROUND))
    if content.find("image[@model='95']") is None:
        image = ET.Element("image", id="328", model="95")
        content.insert(0, image)
        properties = ET.SubElement(image, "properties")
        ET.SubElement(properties, "property", id="2", value="false")
        ET.SubElement(properties, "property", id="3", value="true")
    place(content.find("image[@model='95']"), (LEFT, TOP, WIDTH, HEIGHT))
    place(content.find("label[@model='80']"), (LEFT + 22, TOP + 3, WIDTH - 53, 48))
    for row in range(ROWS):
        place(content.find(f"label[@model='{81 + row}']"), code_rect(row))
        place(content.find(f"label[@model='{91 + row}']"), detail_rect(row))
    place(content.find("button[@action='23']"), READ_RECT)
    ET.indent(tree, space="  ")
    tree.write(path, encoding="utf-8", xml_declaration=True)


def background():
    image = Image.new("RGBA", (WIDTH, HEIGHT))
    draw = ImageDraw.Draw(image)
    draw.rounded_rectangle((0, 0, WIDTH - 1, HEADER_HEIGHT - 1), radius=12, fill="#222d3b")
    for row in range(ROWS):
        top = ROW_TOP + row * ROW_PITCH
        draw.rounded_rectangle((0, top, WIDTH - 1, top + ROW_HEIGHT - 1), radius=10, fill="#181c23")
        draw.line((347, top + 10, 347, top + ROW_HEIGHT - 11), fill="#2c3542", width=2)
    return image


def archive(path):
    data = BytesIO()
    background().save(data, format="PNG", optimize=True)
    with ZipFile(path, "w", ZIP_DEFLATED) as images:
        images.writestr(ZipInfo(f"{BACKGROUND}.png", date_time=(2026, 1, 1, 0, 0, 0)),
                        data.getvalue(), ZIP_DEFLATED)


if __name__ == "__main__":
    description(PLUGIN / "EngineCodes.xml")
    archive(PLUGIN / "EngineCodes_ALL_Images.zip")
