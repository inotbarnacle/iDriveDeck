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

    def test_candidate_and_new_upstream_payloads_stage_together(self):
        with tempfile.TemporaryDirectory() as directory:
            repo, helper, installer, full, entry, name = self.fixture(Path(directory))
            candidate = Path(directory) / 'candidate.zip'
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
            compact = installer / 'payload/entrynav/800x480'
            self.assertEqual(json.loads((compact / 'SHA256.json').read_text())[name], sha256((compact / name).read_bytes()).hexdigest())
            with tarfile.open(compact / name) as archive:
                files = {member.name: archive.extractfile(member).read() for member in archive if member.isfile()}
            for row in files['boostdeck/MD5SUMS'].decode().splitlines():
                digest, path = row.split('  ', 1)
                self.assertEqual(md5(files['boostdeck/' + path]).hexdigest(), digest)

    def test_default_omits_stale_powerdeck_and_keeps_new_payloads(self):
        with tempfile.TemporaryDirectory() as directory:
            repo, helper, installer, full, entry, name = self.fixture(Path(directory))
            stale = installer / 'payload/PowerDeck';stale.mkdir(parents=True)
            (stale / 'old').write_bytes(b'stale')
            with patch.object(stage, 'GROUPS', {}), patch.object(stage, 'preview_directory'):
                stage.stage(repo, helper, installer, fullscreen=full, entrynav=entry)
            self.assertFalse(stale.exists())
            self.assertTrue((installer / 'payload/ID6Fixture/ID6Fixture.xml').is_file())
            self.assertTrue((installer / 'payload/entrynav' / name).is_file())


if __name__ == '__main__':
    unittest.main()
