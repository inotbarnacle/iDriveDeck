"""Generate real ShiftDeck resources and verify alignment across all signal levels."""
from io import BytesIO
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import xml.etree.ElementTree as ET
from zipfile import ZipFile

from PIL import Image, ImageChops
import extend_shift_n57
import make_drive_apps
import shift_art as art

NATIVE = Path(__file__).resolve().parents[1]/'native'


class ShiftLayoutTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.directory = tempfile.TemporaryDirectory(prefix='shift-layout-')
        root = Path(cls.directory.name)
        manifests = root/'manifests'
        manifests.mkdir()
        (root/'src/plugins').mkdir(parents=True)
        (manifests/'BoostDeck.manifest').write_bytes((NATIVE/'manifests/BoostDeck.manifest').read_bytes())
        with patch.object(make_drive_apps, 'ROOT', manifests):
            make_drive_apps.shift_app()
        cls.xml = manifests/'ShiftDeck.xml'
        extend_shift_n57.update_xml(cls.xml)
        base = manifests/'ShiftDeck_ALL_Images.zip'
        output = root/'images.zip'
        extend_shift_n57.update_images(base, output)
        cls.tree = ET.parse(cls.xml)
        cls.archive = ZipFile(output)

    @classmethod
    def tearDownClass(cls):
        cls.archive.close()
        cls.directory.cleanup()

    def image(self, identifier):
        return Image.open(BytesIO(self.archive.read(f'{identifier}.png'))).convert('RGBA')

    def component(self, identifier):
        return self.tree.find(f".//hmiState[@id='100']/components/*[@id='{identifier}']")

    def properties(self, identifier):
        return {int(node.get('id')): node.get('value')
                for node in self.component(identifier).findall('properties/property')}

    def test_artwork_matches_native_viewports_without_aspect_distortion(self):
        for component in (200, 201, 202, 203, 212, 213, 214, 250, 251, 253):
            with self.subTest(component=component):
                node = self.component(component)
                model = self.tree.find(f".//models/imageIdModel[@id='{node.get('model')}']")
                props = self.properties(component)
                self.assertEqual(self.image(model.get('imageId')).size, (int(props[9]), int(props[10])))
        for bank, count in ((art.SWEEP_BASE, 129), (art.SWEEP_ALERT, 129),
                            (art.N57_SWEEP_NORMAL, 129), (art.N57_SWEEP_WARNING, 129),
                            (art.N57_BAR_BASE, 33), (art.N57_BAR_WARN, 33), (art.N57_BAR_WARNING, 33)):
            for step in (0, count//2, count-1):
                self.assertEqual(self.image(bank+step).size, (art.BAR_WIDTH, art.BAR_HEIGHT))
        self.assertEqual(self.image(art.N57_SCALE).size, (art.BAR_WIDTH, art.SCALE_HEIGHT))
        for identifier in (art.SHIFT_ON, art.N57_SHIFT_WARNING):
            self.assertEqual(self.image(identifier).size, art.SHIFT_SIZE)

    def test_n57_markers_follow_bar_and_window_caption_and_value_share_a_centre(self):
        bar = self.properties(200)
        for component, rpm in ((250, 4600), (251, 4800)):
            marker = self.properties(component)
            self.assertEqual(int(marker[21])+int(marker[10]), int(bar[21]))
            self.assertEqual(int(marker[20])+3, art.BAR_X+art.n57_axis_x(rpm))
        label, legend = self.properties(252), self.properties(253)
        self.assertEqual(label[20], legend[20])
        self.assertEqual(label[9], legend[9])
        self.assertEqual(label[17], '1')
        target = self.properties(202)
        self.assertEqual(int(legend[20])+int(legend[9]), int(target[20])+int(target[9]))
        self.assertEqual(legend[21], target[21])

    def test_warning_lights_stay_in_place_and_target_text_fits_its_real_width(self):
        normal = self.image(art.LIGHT_BASE+12)
        warning = self.image(art.N57_LIGHTS_WARNING)
        self.assertEqual(warning.size, normal.size)
        self.assertIsNone(ImageChops.difference(normal.getchannel('A'), warning.getchannel('A')).getbbox())
        for index in range(12):
            self.assertEqual(warning.getpixel((277+50*index, 17)), (*Image.new('RGB', (1, 1), art.YELLOW).getpixel((0, 0)), 255))
        for bank, color in ((art.N57_SWEEP_NORMAL, '#409af6'), (art.N57_SWEEP_WARNING, art.YELLOW)):
            image = self.image(bank+art.SWEEP_STEPS)
            expected = (*Image.new('RGB', (1, 1), color).getpixel((0, 0)), 255)
            for segment in range(16):
                x = round(art.BAR_START+(segment+.5)*art.BAR_PITCH+art.BAR_SLANT/2)
                self.assertEqual(image.getpixel((x, art.BAR_HEIGHT//2)), expected)
        for index, rpm in enumerate(art.TARGETS):
            image = self.image(art.TARGET_BASE+index)
            self.assertEqual(image.size, (art.TARGET_WIDTH, art.TARGET_HEIGHT))
            bounds = image.getchannel('A').getbbox()
            self.assertGreater(bounds[0], 0)
            self.assertLess(bounds[2], image.width)
            self.assertLess(bounds[3], image.height)
            _, draw = art.art(image.size)
            bounds = art.boxed_text(draw, (6, 31, art.TARGET_WIDTH-6, 100), str(rpm), 68)
            self.assertTrue(6 <= bounds[0] < bounds[2] <= art.TARGET_WIDTH-6)
            self.assertTrue(31 <= bounds[1] < bounds[3] <= 100)

    def test_extending_existing_resources_is_idempotent_and_preserves_options(self):
        before = self.xml.read_bytes()
        legacy = ET.parse(self.xml)
        for component, values in ((250, {21: 239}), (251, {21: 239}),
                                  (252, {20: 850, 21: 120, 17: 0}), (253, {20: 850, 21: 75})):
            for key, value in values.items():
                node = legacy.find(f".//components/*[@id='{component}']/properties/property[@id='{key}']")
                node.set('value', str(value))
        legacy.write(self.xml, encoding='utf-8', xml_declaration=True)
        extend_shift_n57.update_xml(self.xml)
        self.assertEqual(self.xml.read_bytes(), before)
        extend_shift_n57.update_xml(self.xml)
        self.assertEqual(self.xml.read_bytes(), before)
        app = self.tree.find('pluginApp')
        self.assertEqual(app.find("actions/hmiAction[@id='48']").get('target'), '102')
        self.assertEqual(app.find("actions/hmiAction[@id='120']").get('target'), '103')
        choices = app.findall("hmiStates/hmiState[@id='101']/components/button")
        self.assertEqual([int(node.get('action')) for node in choices], list(range(400, 421)))
        ids = [node.get('id') for node in app.findall('.//components/*')+app.findall('.//optionComponents/*')]
        self.assertEqual(len(ids), len(set(ids)))


if __name__ == '__main__':
    unittest.main()
