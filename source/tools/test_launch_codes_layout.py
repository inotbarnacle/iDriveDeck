"""Check native XML, card backgrounds and value sprites share one 400-pixel layout."""
from io import BytesIO
from pathlib import Path
import re
import tempfile
import unittest
from unittest.mock import patch
from xml.etree import ElementTree as ET
from zipfile import ZipFile

from PIL import Image

import engine_codes_art as codes
import launch_art as launch

NATIVE = Path(__file__).resolve().parents[1] / "native"


def rect(node):
    props = {p.get("id"): int(p.get("value")) for p in node.findall("properties/property")
             if p.get("id") in ("20", "21", "9", "10")}
    return tuple(props[str(key)] for key in (20, 21, 9, 10))


def inside(inner, outer):
    x, y, width, height = inner
    left, top, span, high = outer
    return left <= x and top <= y and x + width <= left + span and y + height <= top + high


class LaunchCodesLayout(unittest.TestCase):
    def test_launch_matches_generated_xml_and_every_sprite_size(self):
        actual = ET.parse(NATIVE / "manifests/LaunchDeck.xml")
        with tempfile.TemporaryDirectory() as directory, patch.object(launch, "PLUGIN", Path(directory)):
            launch.description()
            self.assertEqual(Path(directory, "LaunchDeck.xml").read_bytes(),
                             (NATIVE / "manifests/LaunchDeck.xml").read_bytes())
        images = launch.assets()
        with ZipFile(NATIVE / "manifests/LaunchDeck_ALL_Images.zip") as archive:
            models = {m.get("id"): m.get("imageId") for m in actual.findall("pluginApp/models/imageIdModel")}
            for node in actual.findall("pluginApp/hmiStates/hmiState[@id='100']/components/image"):
                box = rect(node)
                self.assertTrue(inside(box, (0, 0, 1236, 400)), node.attrib)
                image_id = int(models[node.get("model")])
                image = Image.open(BytesIO(archive.read(f"{image_id}.png")))
                self.assertEqual(image.size, box[2:], node.attrib)
                self.assertEqual(image.size, images[image_id].size)

    def test_launch_bar_titles_and_values_do_not_overlap(self):
        self.assertLessEqual(launch.BIG_Y + launch.BIG_H + 10, launch.BAR_RECT[1])
        self.assertLessEqual(launch.BAR_RECT[1] + launch.BAR_RECT[3] + 12, launch.CARD_Y)
        images = launch.assets()
        for row, title in enumerate(launch.CARDS):
            card = (launch.card_x(row), launch.CARD_Y, launch.CARD_W, launch.CARD_H)
            title_bottom = launch.CARD_Y + 20 + launch.font(20, condensed=True).getbbox(title, anchor="mm")[3]
            for glyph in range(11):
                ink = images[launch.SMALL_BASE + glyph].getbbox()
                self.assertIsNotNone(ink)
                self.assertGreater(launch.CARD_Y + 40 + ink[1], title_bottom + 4)
            for char in range(launch.CARD_CHARS[row]):
                self.assertTrue(inside((launch.small_x(row, char), launch.CARD_Y + 40,
                                        launch.SMALL_W, launch.SMALL_H), card))
            self.assertTrue(inside(card, (launch.LEFT, launch.TOP, launch.WIDTH, launch.HEIGHT)))
        for mode in range(len(launch.MODES)):
            self.assertEqual(images[launch.BACKGROUND + mode].size, (launch.WIDTH, launch.HEIGHT))

    def test_codes_four_rows_match_cards_and_native_page_size(self):
        path = NATIVE / "manifests/EngineCodes.xml"
        original = path.read_bytes()
        with tempfile.TemporaryDirectory() as directory:
            generated = Path(directory) / path.name
            generated.write_bytes(original)
            codes.description(generated)
            self.assertEqual(generated.read_bytes(), original)
        tree = ET.fromstring(original)
        content = tree.find("pluginApp/hmiStates/hmiState[@id='101']/components")
        panel = rect(content.find("image[@model='95']"))
        self.assertEqual(panel, (codes.LEFT, codes.TOP, codes.WIDTH, codes.HEIGHT))
        with ZipFile(NATIVE / "manifests/EngineCodes_ALL_Images.zip") as archive:
            image = Image.open(BytesIO(archive.read(f"{codes.BACKGROUND}.png"))).convert("RGBA")
        self.assertEqual(image.size, panel[2:])
        self.assertEqual(image.tobytes(), codes.background().tobytes())
        header = rect(content.find("label[@model='80']"))
        self.assertTrue(inside(header, (codes.LEFT, codes.TOP, codes.WIDTH, codes.HEADER_HEIGHT)))
        for row in range(codes.ROWS):
            card = (codes.LEFT, codes.TOP + codes.ROW_TOP + row * codes.ROW_PITCH,
                    codes.WIDTH, codes.ROW_HEIGHT)
            for model, expected in ((81 + row, codes.code_rect(row)), (91 + row, codes.detail_rect(row))):
                box = rect(content.find(f"label[@model='{model}']"))
                self.assertEqual(box, expected)
                self.assertTrue(inside(box, card), model)
            self.assertEqual(image.getpixel((10, codes.ROW_TOP + row * codes.ROW_PITCH + 30)),
                             (24, 28, 35, 255))
            self.assertTrue(inside(card, (0, 0, 1236, 400)))
        source = (NATIVE / "src/plugins/engine_codes.cpp").read_text()
        self.assertEqual(int(re.search(r"kCodePageSize\s*=\s*(\d+)", source)[1]), codes.ROWS)
        read = content.find("button[@action='23']")
        self.assertEqual(rect(read), codes.READ_RECT)
        self.assertTrue(inside(rect(read), (0, 0, 1236, 400)))
        self.assertGreater(codes.READ_RECT[1], codes.TOP + codes.HEIGHT)
        self.assertEqual(tree.find("pluginApp/actions/hmiAction[@id='25']").get("target"), "102")
        confirm = tree.find("pluginApp/hmiStates/hmiState[@id='102']")
        self.assertEqual(confirm.get("parentId"), "101")
        self.assertIsNotNone(confirm.find("components/button[@action='27']"))


if __name__ == "__main__":
    unittest.main()
