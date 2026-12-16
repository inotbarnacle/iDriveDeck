"""SportDeck N57 source, legacy saved RPM curves, and generated RHMI resources."""
from io import BytesIO
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET
from zipfile import ZipFile

from PIL import Image

NATIVE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(NATIVE.parent / "tools"))
import make_sportdeck as layout
import power_graph_art as graph


class SportDeckResourcesTest(unittest.TestCase):
    def document(self):
        with tempfile.TemporaryDirectory() as directory:
            return layout.build_xml(Path(directory))

    def test_value_freshness_and_canonical_bounds(self):
        with tempfile.TemporaryDirectory() as directory:
            output=Path(directory)
            includes=["-Isrc/common", "-Isrc/ipc", "-Isrc/workers", "-Isrc/plugins"]
            subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-DPERF_LAB", *includes,
                            "-c", "src/common/gauge_core.c", "-o", str(output / "core.o")],
                           cwd=NATIVE, check=True, capture_output=True)
            subprocess.run([os.environ.get("CXX", "c++"), "-std=gnu++98", "-Wall", "-Wextra", "-Werror",
                            "-DPERF_LAB", *includes, "tests/test_n57_dashboard_values.cpp", str(output / "core.o"),
                            "-lm", "-o", str(output / "check")], cwd=NATIVE, check=True, capture_output=True)
            result=subprocess.run([str(output / "check")], capture_output=True, text=True, timeout=8)
            self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
            self.assertIn("OK", result.stdout)

    def test_generated_resource_parity_and_references(self):
        with tempfile.TemporaryDirectory() as directory:
            output=Path(directory)
            layout.generate(output)
            self.assertEqual({p.name for p in output.iterdir()}, {"SportDeck.xml", "SportDeck_ALL_Images.zip"})
            self.assertEqual((output / "SportDeck.xml").read_bytes(), (NATIVE / "manifests/SportDeck.xml").read_bytes())
            app=ET.parse(output / "SportDeck.xml").find("pluginApp")
            with ZipFile(output / "SportDeck_ALL_Images.zip") as generated, ZipFile(NATIVE / "manifests/SportDeck_ALL_Images.zip") as committed:
                self.assertEqual(sorted(generated.namelist()), sorted(committed.namelist()))
                names=generated.namelist()
                self.assertEqual(len(names), len(set(names)))
                for name in names:
                    self.assertEqual(generated.read(name), committed.read(name), name)
                for model in app.findall("models/imageIdModel"):
                    image=Image.open(BytesIO(generated.read(model.get("imageId") + ".png")))
                    self.assertGreater(image.width, 0)
            # The exact 006 HMI shares one object registry and truncates large component lists.
            ids=[node.get("id") for node in app.iter() if node.tag != "property" and node.get("id") is not None]
            self.assertEqual(len(ids), len(set(ids)), "global object IDs")
            for state in app.findall("hmiStates/hmiState"):
                self.assertLessEqual(len(state.findall("components/*")), 64)

    def test_content_fits_main_and_saved_wide_display_canvases(self):
        app=self.document().find("pluginApp")
        for state in app.findall("hmiStates/hmiState"):
            width,height=(graph.WIDTH, 420) if state.get("id") == "111" else layout.DASHBOARD_SIZE
            for node in state.findall("components/*"):
                props={int(p.get("id")): p.get("value") for p in node.findall("properties/property")}
                if {20, 21, 9, 10}.issubset(props):
                    x,y,w,h=[int(props[k]) for k in (20,21,9,10)]
                    self.assertGreaterEqual(x,0)
                    self.assertGreaterEqual(y,0)
                    self.assertLessEqual(x+w,width,(state.get("id"),node.attrib))
                    self.assertLessEqual(y+h,height,(state.get("id"),node.attrib))

    def test_n57_identity_and_existing_sportdeck_connector(self):
        sport=(NATIVE / "src/plugins/sport_deck.cpp").read_text()
        helper=(NATIVE / "src/plugins/sport_n57.h").read_text()
        self.assertIn('"--n57-sgbd"', sport)
        self.assertIn("n57_settings(&current)==1", sport)
        self.assertIn("BD_BIT(BD_RPM)|BD_BIT(BD_TORQUE)|BD_BIT(BD_POWER)", helper)
        manifest=ET.parse(NATIVE / "manifests/SportDeck.manifest")
        self.assertEqual(manifest.findtext("config/dependencies/pluginAppConnector/id"), "244")
        self.assertIn("/SportDeck", manifest.findtext("file"))
        self.assertFalse((NATIVE / "src/plugins/power_deck.cpp").exists())
        self.assertFalse((NATIVE / "manifests/PowerDeck.manifest").exists())


    def test_saved_rpm_plot_has_two_series_and_independent_axes(self):
        app = self.document().find("pluginApp")
        page = app.find("hmiStates/hmiState[@id='111']")
        self.assertEqual(page.get("text"), "SportDeck - RPM curves")
        components = page.find("components")
        self.assertEqual(len(components), 50)
        for series in range(2):
            for line in range(24):
                index = series * 24 + line
                image = components.find(f"image[@id='{4000 + index}']")
                self.assertEqual(image.get("model"), str(2400 + index))
                properties = {int(item.get("id")): item.get("value") for item in image.findall("properties/property")}
                self.assertEqual([int(properties[key]) for key in (20, 21, 9, 10)], [graph.SAVED_LEFT + line * graph.SAVED_STEP, 30, 64, 3])
        self.assertEqual(app.find("models/imageIdModel[@id='2499']").get("imageId"), "64300")
        # Curves stay clear; the footer is the only dynamic peak summary.
        self.assertEqual([node.get("model") for node in components.findall("label")],
                         ["2500"])
        self.assertIsNone(app.find("models/raDataModel[@id='2510']"))
        self.assertIsNone(app.find("models/raDataModel[@id='2520']"))
        footer = components.find("label[@id='4181']")
        properties = {int(item.get("id")): int(item.get("value")) for item in footer.findall("properties/property")
                      if item.get("id") in ("20", "21", "9", "10")}
        self.assertEqual([properties[key] for key in (20, 21, 9, 10)], [0, 370, graph.WIDTH, 50])
        self.assertIsNone(app.find("hmiStates/hmiState[@id='110']"))
        self.assertIsNone(app.find("actions/hmiAction[@id='162']"))
        self.assertEqual([button.get("text") for button in app.findall("hmiStates/hmiState[@id='100']/optionComponents/button")][-3:],
                         ["Start measurement", "Stop and save", "Saved measurement"])
        self.assertFalse(any(2000 <= int(model.get("id")) <= 2300 for model in app.find("models")))
        for state in app.findall("hmiStates/hmiState[@id='111']"):
            for component in state.findall("components/*"):
                properties = {int(item.get("id")): item.get("value") for item in component.findall("properties/property")}
                if {20, 21, 9, 10}.issubset(properties):
                    x, y, width, height = [int(properties[key]) for key in (20, 21, 9, 10)]
                    self.assertGreaterEqual(x, 0)
                    self.assertGreaterEqual(y, 0)
                    self.assertLessEqual(x + width, graph.WIDTH)
                    self.assertLessEqual(y + height, 420)

    def test_saved_slope_bitmaps_preserve_series_and_geometry(self):
        images = dict(graph.bitmaps())
        with ZipFile(NATIVE / "manifests/SportDeck_ALL_Images.zip") as archive:
            self.assertFalse(any(61000 <= int(Path(name).stem) < 63000 for name in archive.namelist()))
            for identifier, expected in images.items():
                actual = Image.open(BytesIO(archive.read(f"{identifier}.png"))).convert("RGBA")
                self.assertEqual(actual.size, expected.size, identifier)
                self.assertEqual(actual.tobytes(), expected.tobytes(), identifier)
        self.assertEqual(images[64202].size, (1, 1))
        self.assertEqual(images[64300].size, (graph.WIDTH, 370))
        self.assertNotIn(64301, images)
        for series in range(2):
            for delta in (-300, -149, 0, 149, 300):
                image = images[63000 + series * 601 + delta + 300]
                self.assertEqual(image.size, (64, abs(delta) + 3))
                first = 1 if delta >= 0 else 1 - delta
                second = 1 + delta if delta >= 0 else 1
                self.assertGreater(image.getpixel((0, first))[3], 0)
                self.assertGreater(image.getpixel((graph.SAVED_STEP, second))[3], 0)
                # The 2 px stroke can cover x=36; its padded tail stays transparent.
                self.assertIsNone(image.getchannel("A").crop((graph.SAVED_STEP+2, 0, 64, image.height)).getbbox())
        # Both power units use the 6000-RPM end as their common axis spine.
        self.assertEqual(graph.SAVED_LEFT + (graph.SAVED_POINTS - 1) * graph.SAVED_STEP, graph.WIDTH-158)

    def test_saved_power_labels_are_smaller_paired_units_on_the_same_row(self):
        self.assertEqual(graph.SAVED_LEVELS, (400,))
        self.assertEqual(graph.METRIC_PS_KW, 0.73549875)
        font = graph.shift_art.font(18)
        red = (255, 69, 72, 255)
        blue = (123, 210, 255, 255)
        gray = (169, 185, 201, 255)
        image = graph.saved_background(400)
        ticks = graph.saved_power_ticks(400)
        self.assertEqual([kw for kw, _ in ticks], list(range(0, 401, 50)))
        for kw, y in ticks:
            self.assertLessEqual(abs(y - (330 - 300 * kw / 400)), 0.5)
            self.assertEqual(image.getpixel((graph.SAVED_RIGHT, y)), red)
        pairs = graph.saved_power_labels(400)
        self.assertEqual(pairs, [(0, 0, 330), (100, 136, 255), (200, 272, 180),
                                 (300, 408, 105), (400, 544, 30)])
        for kw, ps, y in pairs:
            self.assertLessEqual(abs(ps * 0.73549875 - kw), 0.73549875 / 2)
            for left, right, color in ((graph.SAVED_RIGHT+22, graph.SAVED_RIGHT+51, red), (graph.SAVED_RIGHT+56, graph.SAVED_RIGHT+68, gray), (graph.SAVED_RIGHT+74, graph.SAVED_RIGHT+103, blue)):
                pixels = image.crop((left, y - 9, right, y + 10)).getcolors(maxcolors=2048) or []
                self.assertTrue(any(p[:3] == color[:3] and p[3] for _, p in pixels))
            self.assertLessEqual(font.getbbox(str(ps))[2], graph.WIDTH-(graph.SAVED_RIGHT+74))
        # Paired labels derive PS from each kW major tick; no independent PS scale.
        self.assertEqual(graph.saved_power_ticks(400)[1], (50, 293))
        with self.assertRaises(ValueError):
            graph.saved_power_ticks(650)



if __name__ == "__main__":
    unittest.main()
