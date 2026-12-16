"""Native rail-range controls preserve the upstream dashboard and N57 selectors."""
import importlib.util
import json
from io import BytesIO
from pathlib import Path
import sys
import tempfile
import unittest
from xml.etree import ElementTree as ET
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
XML = ROOT / "native/manifests/BoostDeck.xml"
sys.path.insert(0, str(ROOT / "tools"))


class BoostScaleResources(unittest.TestCase):
    def setUp(self):
        self.current = ET.parse(XML)

    def test_generator_reproduces_committed_layout(self):
        spec = importlib.util.spec_from_file_location("boost_generator", ROOT / "tools/make_boostdeck_extended.py")
        generator = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(generator)
        with tempfile.TemporaryDirectory() as directory:
            generated = Path(directory) / "BoostDeck.xml"
            generated.write_bytes(XML.read_bytes())
            generator.XML = generated
            generator.update_xml()
            self.assertEqual(generated.read_bytes(), XML.read_bytes())
        self.assertEqual(generator.SETTINGS[8], ("Diesel rail display scale", 4))

    def test_empty_settings_status_starts_hidden(self):
        label = self.current.find(".//hmiState[@id='520']/components/label[@id='118']")
        self.assertEqual(label.find("properties/property[@id='3']").get("value"), "false")

    def test_preserves_dashboard_geometry_and_existing_images(self):
        fixture = ROOT / "native/tests/upstream_ui/boost-main-9c947a5.json"
        expected = json.loads(fixture.read_text())["components"]
        expected["318"]["10"] = "36"  # The separate unit below gets the remaining height.
        actual = {node.get("id"): {p.get("id"): p.get("value")
                  for p in node.findall("properties/property") if p.get("id") in {"20", "21", "9", "10"}}
                  for node in self.current.findall(".//hmiState[@id='100']/components/*")}
        self.assertEqual(set(actual), set(expected) | {"319"})
        self.assertEqual({key: actual[key] for key in expected}, expected)
        unit = self.current.find(".//hmiState[@id='100']/components/label[@id='319']")
        self.assertEqual(unit.get("model"), "380")
        self.assertEqual(actual["319"], {"20": "1080", "21": "373", "9": "112", "10": "40"})
        self.assertIsNotNone(self.current.find(".//models/raDataModel[@id='380'][@modelType='Richtext']"))
        with ZipFile(ROOT.parent / "packages/dashboard.zip") as package:
            original = ET.fromstring(package.read("BoostDeck/BoostDeck.xml"))
        for model in original.findall(".//models/imageIdModel"):
            if model.get("id") in {"64801", "65300"}:  # Packaging's preview and accent overlays.
                continue
            self.assertEqual(model.attrib, self.current.find(f".//models/imageIdModel[@id='{model.get('id')}']").attrib)

    def test_radio_callbacks_models_and_return_destination(self):
        self.assertEqual(self.current.find(".//hmiAction[@id='529']").get("target"), "529")
        self.assertEqual(self.current.find(".//hmiState[@id='520']/components/button[@model='128']").get("action"), "529")
        for choice in range(4):
            radio = self.current.find(f".//hmiState[@id='529']/components/radiobutton[@id='{860+choice}']")
            self.assertEqual(radio.get("model"), str(5160+choice))
            self.assertEqual(radio.get("textModel"), str(860+choice))
            self.assertEqual(radio.get("action"), str(2160+choice))
            action = self.current.find(f".//combinedAction[@id='{2160+choice}']/actions")
            self.assertEqual(action.find("raAction").get("id"), str(2560+choice))
            self.assertEqual(action.find("hmiAction").get("target"), "520")

    def test_connector_namespaces_and_n57_profile_controls(self):
        manifest = ET.parse(ROOT / "native/manifests/BoostDeck.manifest")
        self.assertEqual(manifest.findtext(".//pluginAppConnector/id"), "100")
        for selector in (".//models/*", ".//pluginApp/actions/*", ".//hmiState"):
            ids = [node.get("id") for node in self.current.findall(selector)]
            self.assertEqual(len(ids), len(set(ids)))
        models = {node.get("id") for node in self.current.findall(".//models/*")}
        for node in self.current.findall(".//hmiState/*/*"):
            for attribute in ("model", "textModel"):
                if attribute in node.attrib:
                    self.assertIn(node.get(attribute), models)
        profile = self.current.findall(".//hmiState[@id='501']/components/radiobutton")
        self.assertEqual([p.get("text") for p in profile], ["Gasoline", "Diesel / pinned N57",
                         "Hide emissions gauges", "Show emissions gauges"])

    def test_regenerated_native_pixels_and_complete_21_color_palette(self):
        from make_boostdeck_extended import update_images
        from make_bars import COLORS
        from PIL import Image, ImageChops, ImageStat
        self.assertEqual(len(COLORS), 21)
        with ZipFile(ROOT.parent / "packages/dashboard.zip") as package, tempfile.TemporaryDirectory() as directory:
            original_bytes = package.read("BoostDeck/BoostDeck_ALL_Images.zip")
            source, generated = Path(directory)/"original.zip", Path(directory)/"generated.zip"
            source.write_bytes(original_bytes)
            update_images(source, generated)
            with ZipFile(BytesIO(original_bytes)) as original, ZipFile(generated) as updated:
                overlays = {"64802.png", *(f"{65200+i}.png" for i in range(21))}
                old_native = set(original.namelist()) - overlays
                self.assertTrue(old_native <= set(updated.namelist()))
                fixed = {name for name in old_native if not (55000 <= int(Path(name).stem) < 56300
                                                           or int(Path(name).stem) >= 56999)}
                expected = fixed | {"55000.png", "58000.png", "56999.png", "57000.png", "57001.png"}
                for index in range(21):
                    expected.update(f"{55000+index*32+step}.png" for step in range(1, 33))
                    expected.update(f"{58000+index*20+step}.png" for step in range(1, 21))
                    expected.update(f"{57002+index*13+step}.png" for step in range(13))
                self.assertEqual(set(updated.namelist()), expected)
                for name in old_native:
                    a = Image.open(BytesIO(original.read(name))).convert("RGBA")
                    b = Image.open(BytesIO(updated.read(name))).convert("RGBA")
                    self.assertEqual(a.size, b.size, name)
                    if 57001 <= int(Path(name).stem) < 58000:
                        # The 40-color dial quantizer varies across Pillow builds. Keep its
                        # shape/colour error below half an 8-bit level per channel on average.
                        self.assertLess(max(ImageStat.Stat(ImageChops.difference(a, b)).mean), 0.5, name)
                        black = Image.new("RGBA", a.size, "black")
                        visible = ImageChops.difference(Image.alpha_composite(black, a).convert("RGB"),
                                                       Image.alpha_composite(black, b).convert("RGB"))
                        self.assertLess(max(ImageStat.Stat(visible).mean), 0.25, name)
                    else:
                        self.assertEqual(a.tobytes(), b.tobytes(), name)
                for index, color in enumerate(COLORS):
                    rgb = tuple(bytes.fromhex(color.lstrip("#"))) + (255,)
                    bar = Image.open(BytesIO(updated.read(f"{55000+index*32+32}.png"))).convert("RGBA")
                    vertical = Image.open(BytesIO(updated.read(f"{58000+index*20+20}.png"))).convert("RGBA")
                    self.assertEqual(bar.size, (240, 12))
                    self.assertEqual(vertical.size, (40, 250))
                    self.assertEqual(bar.getpixel((120, 6)), rgb)
                    self.assertEqual(vertical.getpixel((20, 125)), rgb)

    def test_candidate_reapplies_packaged_accent_and_preview_without_changing_native_pixels(self):
        import package_n57
        from PIL import Image
        from paint_app_accents import accent_colors
        files = package_n57.app_resources("BoostDeck")
        tree = ET.fromstring(files["BoostDeck.xml"])
        self.assertEqual(tree.find(".//entryButton").get("previewModel"), "64803")
        self.assertIsNotNone(tree.find(".//hmiState[@id='100']/components/image[@id='65301'][@model='65300']"))
        self.assertEqual(tree.find(".//models/imageIdModel[@id='65300']").get("imageId"), "65200")
        palette = accent_colors((ROOT / "native/src/common/deck_accent.h").read_text())
        self.assertEqual(len(palette), 21)
        with ZipFile(BytesIO(files["BoostDeck_ALL_Images.zip"])) as packaged, \
                ZipFile(ROOT / "native/manifests/BoostDeck_ALL_Images.zip") as native:
            for name in native.namelist():
                self.assertEqual(native.read(name), packaged.read(name), name)
            self.assertIn("64802.png", packaged.namelist())
            for index, rgb in enumerate(palette):
                bitmap = Image.open(BytesIO(packaged.read(f"{65200+index}.png"))).convert("RGBA")
                self.assertEqual(bitmap.size, (1260, 3))
                self.assertEqual(bitmap.getpixel((630, 1)), (*bytes.fromhex(rgb), 255))


if __name__ == "__main__":
    unittest.main()
