"""Experimental addressed MOST xDrive against a synthetic drivetrain, never a vehicle."""
import os
from pathlib import Path
import re
import signal
import socket
import subprocess
import time
import unittest

from test_oneshot_most import fake_env
import test_drive_apps

BUILD = Path(__file__).resolve().parents[1] / 'build'


class XDriveMostStatusTest(unittest.TestCase):
    def run_worker(self, mode='xdrive-awd', action='--status', value=0, owner='TEST0000000000001', pin='010203'):
        with socket.socket() as closed:
            closed.bind(('127.0.0.1', 0))
            args=[BUILD/'xdrive-control', '--host', '127.0.0.1', action, str(value),
                  '--port', str(closed.getsockname()[1])]
            if pin is not None:
                args += ['--n57-sgbd', pin]
            env=fake_env(mode)
            env['NBTEVO_OWN_VIN']=owner
            return subprocess.run(args, capture_output=True, text=True, timeout=15, env=env)

    def assert_closed(self, result):
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('unregister_target=1 unregister_client=1 free=1', result.stderr)
        for port in (42861, 42974):
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
                sock.bind(('127.0.0.1', port))

    def test_status_falls_back_and_addresses_each_ecu(self):
        for mode, label in [('xdrive-awd', 'AWD'), ('xdrive-rwd', 'RWD'), ('xdrive-short', 'AWD')]:
            with self.subTest(mode=mode):
                result = self.run_worker(mode)
                self.assertEqual(result.stdout, f'Transfer case reports {label}.\n')
                # A status read never probes DSC control access or issues a write.
                self.assertEqual(re.findall(r'FAKE-XDRIVE ecu=(\w+) q=(\w+)', result.stderr),
                                 [('29', '22F150'), ('19', '22F150'), ('19', '224002')])
                self.assert_closed(result)

    def test_dsc10_on_most_remains_read_only_with_an_n57_pin(self):
        status = self.run_worker('xdrive-dsc10')
        self.assertEqual(status.stdout, 'Read-only profile. Transfer case reports AWD.\n')
        self.assert_closed(status)
        for value in (0, 1):
            with self.subTest(value=value):
                result = self.run_worker('xdrive-dsc10', '--drive-mode', value)
                self.assertEqual(result.stdout, 'Mode changes are unavailable for this DSC.\n')
                self.assertEqual(re.findall(r'FAKE-XDRIVE ecu=(\w+) q=(\w+)', result.stderr),
                                 [('29', '22F150')])
                self.assert_closed(result)

    def test_refused_silent_wrong_ecu_and_unknown_lmv_never_report_mode(self):
        for mode in ('xdrive-refused', 'xdrive-silent', 'xdrive-mismatch', 'xdrive-off', 'xdrive-unknown'):
            with self.subTest(mode=mode):
                result = self.run_worker(mode)
                self.assertTrue(result.stdout.strip(), result.stderr)
                self.assertNotIn('Experimental MOST', result.stdout)
                self.assertNotIn('Transfer case reports AWD', result.stdout)
                self.assertNotIn('Transfer case reports RWD', result.stdout)
                self.assert_closed(result)

    def test_unpinned_mode_change_never_opens_most(self):
        result = self.run_worker(action='--drive-mode', pin=None)
        self.assertIn('No mode change sent.', result.stdout)
        self.assertNotIn('FAKE-MOST', result.stderr)
        self.assertNotIn('FAKE-XDRIVE', result.stderr)

    def test_connected_hsfz_failure_does_not_migrate_a_control_transaction(self):
        env=fake_env('xdrive-control')
        env['NBTEVO_OWN_VIN']='TEST0000000000001'
        error=test_drive_apps.DriveAppsTest.run_worker(self,'xdrive-control',
            ['--drive-mode','0','--n57-sgbd','010203'],[('22f150',[])],
            targets=['29'],env=env,stream='stderr')
        self.assertNotIn('FAKE-MOST',error)

    def test_hud_owner_blocks_open_and_receives_yield_request(self):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as hud:
            hud.bind(('127.0.0.1', 42974))
            hud.settimeout(1)
            result = self.run_worker()
            self.assertIn('unavailable or busy', result.stdout)
            self.assertNotIn('FAKE-XDRIVE', result.stderr)
            self.assertTrue(hud.recv(16))

    def test_missing_most_server_releases_ownership(self):
        result = self.run_worker('no-server')
        self.assertIn('route unavailable', result.stdout)
        self.assertNotIn('Transfer case reports', result.stdout)
        self.assertEqual(result.returncode, 0)
        for port in (42861, 42974):
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
                sock.bind(('127.0.0.1', port))

    def test_rwd_and_awd_write_exactly_once_then_confirm_transfer_case(self):
        for value, label in ((0,'RWD'),(1,'AWD')):
            with self.subTest(value=value):
                result=self.run_worker('xdrive-rwd' if value else 'xdrive-awd','--drive-mode',value)
                self.assertIn('Transfer case confirms '+label, result.stdout)
                self.assertEqual(re.findall(r'ecu=29 q=(2E\w+)',result.stderr), ['2EDBE10'+str(value)])
                self.assertIn('ecu=18 q=224306',result.stderr)
                self.assertIn('ecu=18 q=22DA27',result.stderr)
                self.assertIn('ecu=12 q=2C01F303595501024C140102',result.stderr)
                self.assertNotRegex(result.stderr,r'q=01(?:0C|0D)')
                self.assert_closed(result)

    def test_all_failed_or_stale_interlocks_block_the_mode_write(self):
        for mode in ('xdrive-not-park','xdrive-bad-park-status','xdrive-wrong-egs','xdrive-wrong-lmv',
                     'xdrive-wrong-pin','xdrive-engine-off','xdrive-moving','xdrive-short-drive','xdrive-slow',
                     'xdrive-unknown','xdrive-silent','xdrive-mismatch','xdrive-egs-unreachable'):
            with self.subTest(mode=mode):
                result=self.run_worker(mode,'--drive-mode')
                self.assertNotRegex(result.stderr,r'ecu=29 q=2E')
                self.assertNotIn('Transfer case confirms',result.stdout)
                self.assert_closed(result)

    def test_missing_or_mismatched_owner_blocks_mode_write(self):
        for owner in ('','TEST0000000000002'):
            with self.subTest(owner=owner):
                result=self.run_worker(action='--drive-mode',owner=owner)
                self.assertIn('Owner VIN missing, unreadable or mismatched',result.stdout)
                self.assertNotRegex(result.stderr,r'ecu=29 q=2E')
                self.assert_closed(result)

    def test_write_timeout_does_not_retry_and_uses_lmv_readback(self):
        result=self.run_worker('xdrive-write-timeout','--drive-mode')
        self.assertEqual(result.stderr.count('ecu=29 q=2EDBE100'),1)
        self.assertIn('Transfer case confirms RWD',result.stdout)
        self.assert_closed(result)

    def test_refused_or_unconfirmed_write_is_not_reported_as_success(self):
        for mode in ('xdrive-write-refused','xdrive-not-applied','xdrive-readback-silent'):
            with self.subTest(mode=mode):
                result=self.run_worker(mode,'--drive-mode')
                self.assertEqual(result.stderr.count('ecu=29 q=2EDBE100'),1)
                self.assertNotIn('Transfer case confirms',result.stdout)
                self.assert_closed(result)

    def test_status_holds_lease_and_arbitration_until_sigterm_cleanup(self):
        with socket.socket() as closed:
            closed.bind(('127.0.0.1', 0))
            proc = subprocess.Popen([BUILD/'xdrive-control', '--host', '127.0.0.1', '--status', '0',
                                     '--port', str(closed.getsockname()[1])],
                                    stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                                    env=fake_env('xdrive-silent'))
            try:
                until = time.monotonic() + 4
                seen = ''
                while 'FAKE-XDRIVE' not in seen and time.monotonic() < until:
                    seen += proc.stderr.readline()
                self.assertIn('FAKE-XDRIVE', seen)
                for port in (42861, 42974):
                    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
                        with self.assertRaises(OSError):
                            sock.bind(('127.0.0.1', port))
                proc.send_signal(signal.SIGTERM)
                out, err = proc.communicate(timeout=5)
                self.assertNotIn('Transfer case reports', out)
                self.assertIn('unregister_target=1 unregister_client=1 free=1', seen + err)
                self.assertEqual(proc.returncode, 0)
            finally:
                if proc.poll() is None:
                    proc.kill()
                    proc.communicate()
        for port in (42861, 42974):
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
                sock.bind(('127.0.0.1', port))


if __name__ == '__main__':
    unittest.main()
