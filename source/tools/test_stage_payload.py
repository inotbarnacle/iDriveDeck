"""Keep the optional N57 overlay compatible with upstream full-screen and EntryNav staging."""
from hashlib import md5, sha256
import importlib.util
from io import BytesIO
import json
from pathlib import Path
import tarfile
import tempfile
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location('stage_payload', Path(__file__).parent / 'desktop-installer/stage-payload.py')
stage = importlib.util.module_from_spec(spec)
spec.loader.exec_module(stage)


class StagePayloadTest(unittest.TestCase):
    def fixture(self, root):
        repo, installer, full, entry = (root / name for name in ('repo', 'installer', 'full', 'entry'))
        for directory in (repo / 'source/native', repo / 'source/docs', full / 'ID6Fixture', entry):
            directory.mkdir(parents=True)
        (repo / 'source/native/fileops.c').write_text('test fixture')
        (repo / 'source/docs/installer-profiles.json').write_text('{}')
        helper = root / 'helper';helper.write_bytes(b'test fixture')
        xml = b'<plugin><hmiState><components><label><properties><property id="9" value="200"/><property id="10" value="40"/></properties></label></components></hmiState></plugin>'
        (full / 'ID6Fixture/ID6Fixture.manifest').write_bytes(b'fixture')
        (full / 'ID6Fixture/ID6Fixture.xml').write_bytes(xml)
        files = {'Plugins/Test/Test.xml': xml}
        files['MD5SUMS'] = ''.join(md5(data).hexdigest() + '  ' + name + '\n' for name, data in files.items()).encode()
        output = BytesIO()
        with tarfile.open(fileobj=output, mode='w') as archive:
            for name, data in files.items():
                member = tarfile.TarInfo('boostdeck/' + name)
                member.size = len(data);archive.addfile(member, BytesIO(data))
        name = 'boostdeck-0.1.3-test.1-armhf.tar'
        (entry / name).write_bytes(output.getvalue())
        (entry / 'SHA256.json').write_text(json.dumps({name: sha256(output.getvalue()).hexdigest()}))
        return repo, helper, installer, full, entry, name

    def n57_fullscreen(self, full):
        for menu in ('ID6FullSportDeck', 'ID6LibraryLab', 'ID6FullXDriveControl'):
            path = full / menu
            path.mkdir()
            (path / f'{menu}.manifest').write_bytes(b'fixture')
            (path / f'{menu}.xml').write_bytes((full / 'ID6Fixture/ID6Fixture.xml').read_bytes())
        sport = full / 'ID6FullSportDeck'
        (sport / 'ID6FullSportDeck.xml').write_bytes(b'<plugin><button action="160" /></plugin>')
        for name in ('ID6FullSportDeck/boostdeck-collector-qnx', 'ID6LibraryLab/boostdeck-collector-qnx',
                     'ID6LibraryLab/shift-deck-qnx', 'ID6FullXDriveControl/xdrive-control-qnx'):
            (full / name).write_bytes(b'full-screen --n57-sgbd\0')

    def test_candidate_rejects_mixed_fullscreen_before_changing_payload(self):
        with tempfile.TemporaryDirectory() as directory:
            repo, helper, installer, full, entry, name = self.fixture(Path(directory))
            candidate = Path(directory) / 'candidate.zip'
            self.n57_fullscreen(full)
            stock = full / 'ID6FullXDriveControl/xdrive-control-qnx'
            stock.write_bytes(b'stock worker')
            with self.assertRaisesRegex(ValueError, 'incompatible N57 worker: ID6FullXDriveControl'):
                stage.stage(repo, helper, installer, candidate, fullscreen=full)
            (full / 'ID6FullSportDeck/ID6FullSportDeck.xml').write_bytes(b'<plugin />')
            with self.assertRaisesRegex(ValueError, 'lacks N57 recording controls'):
                stage.stage(repo, helper, installer, candidate, fullscreen=full)
            self.assertFalse(installer.exists())

    def test_candidate_and_new_upstream_payloads_stage_together(self):
        with tempfile.TemporaryDirectory() as directory:
            repo, helper, installer, full, entry, name = self.fixture(Path(directory))
            candidate = Path(directory) / 'candidate.zip'
            self.n57_fullscreen(full)
            compact = installer / 'payload/entrynav/800x480'
            compact.mkdir(parents=True)
            (compact / name).write_bytes(b'old compact archive')
            sport = {'SportDeck.manifest': b'verified candidate fixture',
                     'SportDeck.xml': b'<pluginApps><pluginApp><hmiStates><hmiState id="100"><components /></hmiState></hmiStates></pluginApp></pluginApps>',
                     'boostdeck-collector-qnx': b'candidate worker'}
            with patch.object(stage, 'GROUPS', {'sportdeck': ('SportDeck',)}), \
                    patch.object(stage, 'candidate_apps', return_value={'SportDeck': sport}) as verify, \
                    patch.object(stage, 'preview_directory'):
                stage.stage(repo, helper, installer, candidate, fullscreen=full, entrynav=entry)
            verify.assert_called_once_with(candidate, repo)
            self.assertEqual((installer / 'payload/SportDeck/SportDeck.manifest').read_bytes(), sport['SportDeck.manifest'])
            self.assertTrue((installer / 'payload/layouts/800x480/ID6Fixture.xml').is_file())
            self.assertEqual((installer / 'payload/ID6FullSportDeck/boostdeck-collector-qnx').read_bytes(),
                             b'full-screen --n57-sgbd\0')
            # EntryNav2 fits a verified base archive to the detected viewport in Go.
            self.assertFalse(compact.exists())
            staged = installer / 'payload/entrynav'
            self.assertEqual((staged / name).read_bytes(), (entry / name).read_bytes())
            self.assertEqual(json.loads((staged / 'SHA256.json').read_text())[name],
                             sha256((staged / name).read_bytes()).hexdigest())

    def test_default_omits_stale_powerdeck_and_keeps_new_payloads(self):
        with tempfile.TemporaryDirectory() as directory:
            repo, helper, installer, full, entry, name = self.fixture(Path(directory))
            hud = full / 'HUDDeck'
            hud.mkdir()
            (hud / 'HUDDeck.manifest').write_bytes(b'fixture')
            (hud / 'HUDDeck.xml').write_bytes((full / 'ID6Fixture/ID6Fixture.xml').read_bytes())
            (hud / 'hud-sportbar-qnx').write_bytes(b'HUD worker')
            stale = installer / 'payload/PowerDeck';stale.mkdir(parents=True)
            (stale / 'old').write_bytes(b'stale')
            with patch.object(stage, 'GROUPS', {}), patch.object(stage, 'preview_directory'):
                stage.stage(repo, helper, installer, fullscreen=full, entrynav=entry)
            self.assertFalse(stale.exists())
            self.assertEqual((installer / 'payload/HUDDeck/hud-sportbar-qnx').read_bytes(), b'HUD worker')
            self.assertTrue((installer / 'payload/layouts/800x480/HUDDeck.xml').is_file())
            self.assertTrue((installer / 'payload/ID6Fixture/ID6Fixture.xml').is_file())
            self.assertTrue((installer / 'payload/entrynav' / name).is_file())


if __name__ == '__main__':
    unittest.main()
