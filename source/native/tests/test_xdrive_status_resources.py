"""Keep readable status on each xDrive page without changing confirmation routes."""
from pathlib import Path
import unittest
import xml.etree.ElementTree as ET
from zipfile import ZipFile

NATIVE=Path(__file__).resolve().parents[1]


class XDriveStatusResources(unittest.TestCase):
    def setUp(self):
        self.tree=ET.parse(NATIVE/'manifests/XDriveControl.xml')
        with ZipFile(NATIVE.parents[1]/'packages/xdrive.zip') as archive:
            self.original=ET.fromstring(archive.read('XDriveControl/XDriveControl.xml'))

    def test_status_and_safety_help_use_native_plain_multiline_controls(self):
        node=self.tree.find("pluginApp/models/raListModel[@id='50']")
        self.assertIsNotNone(node)
        self.assertEqual(node.get('modelType'),'Richtext')
        self.assertIsNone(self.tree.find("pluginApp/models/raDataModel[@id='50']"))
        for model in ('51','52'):
            self.assertIsNotNone(self.tree.find(f"pluginApp/models/raDataModel[@id='{model}']"))
        for state,component in ((100,203),(101,206),(102,209)):
            node=self.tree.find(f".//hmiState[@id='{state}']/components/list[@id='{component}']")
            self.assertIsNotNone(node)
            self.assertEqual(node.get('model'),'50')
            self.assertEqual(node.find("properties/property[@id='2']").get('value'),'false')
            self.assertNotIn('action',node.attrib)
        for state,component in ((101,204),(102,207)):
            node=self.tree.find(f".//hmiState[@id='{state}']/components/label[@id='{component}']")
            self.assertIsNotNone(node)
            self.assertIn('Park',node.get('text'))
            self.assertIn('Engine off',node.get('text'))
            self.assertIn('DSC_25',node.get('text'))
            self.assertNotIn('action',node.attrib)

    def test_buttons_and_confirmation_only_mode_actions_stay_upstream(self):
        app=self.tree.find('pluginApp')
        self.assertEqual([(n.tag,n.attrib) for n in app.find('actions')],
                         [(n.tag,n.attrib) for n in self.original.find('pluginApp/actions')])
        # The desktop packaging step adds previewModel to the source entry.
        for key in ('id','action'):
            self.assertEqual(app.find('entryButton').get(key),self.original.find('pluginApp/entryButton').get(key))
        for old in self.original.findall('.//hmiState/components/button'):
            new=app.find(f".//components/button[@id='{old.get('id')}']")
            self.assertEqual(old.attrib,new.attrib)
        self.assertEqual([n.get('action') for n in app.findall("hmiStates/hmiState[@id='100']/components/button")],['21','11','12'])
        self.assertEqual([n.get('id') for n in app.findall(".//button[@action='22']")],['205'])
        self.assertEqual([n.get('id') for n in app.findall(".//button[@action='23']")],['208'])

    def test_ids_models_and_connector_remain_consistent(self):
        app=self.tree.find('pluginApp')
        for section in ('models','actions','hmiStates'):
            ids=[n.get('id') for n in app.findall(section+'/*')]
            self.assertEqual(len(ids),len(set(ids)))
        ids=[n.get('id') for n in app.findall('.//components/*')]
        self.assertEqual(len(ids),len(set(ids)))
        models={n.get('id') for n in app.findall('models/*')}
        for node in app.findall('.//components/*'):
            if 'model' in node.attrib:self.assertIn(node.get('model'),models)
        manifest=ET.parse(NATIVE/'manifests/XDriveControl.manifest')
        self.assertEqual(manifest.findtext('.//pluginAppConnector/id'),'112')
        image_db=manifest.findtext('.//ImageDBFile')
        images=app.findall('models/imageIdModel')
        if images:
            self.assertIsNotNone(image_db)
            self.assertTrue(image_db.startswith('{pluginDir}/'))
            archive_path=NATIVE/'manifests'/image_db.removeprefix('{pluginDir}/')
            if archive_path.is_file():
                with ZipFile(archive_path) as archive:
                    available={Path(name).stem for name in archive.namelist()}
            else:
                with ZipFile(NATIVE.parents[1]/'packages/xdrive.zip') as package:
                    from io import BytesIO
                    with ZipFile(BytesIO(package.read('XDriveControl/'+image_db.removeprefix('{pluginDir}/')))) as archive:
                        available={Path(name).stem for name in archive.namelist()}
            for image in images:self.assertIn(image.get('imageId'),available)
        else:self.assertIsNone(image_db)


if __name__=='__main__':unittest.main()
