"""Packaging regressions; merge transport is substituted, firmware is not built."""
import hashlib
import importlib.util
import json
import pathlib
import subprocess
import tempfile
import unittest
from unittest import mock

SCRIPT = pathlib.Path(__file__).resolve().parents[1] / 'scripts/package_firmware.py'
SPEC = importlib.util.spec_from_file_location('package_firmware', SCRIPT)
packager = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(packager)


class PackagingTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = pathlib.Path(self.temporary.name)
        self.build = self.root / 'build'
        self.dest = self.root / 'dist'
        self.build.mkdir()
        self.config = {'SYNC_WIFI_TX_POWER_QDBM': 34, 'SYNC_BOARD_CORE': True}
        self.project = {'project_name': 'esp32_sync', 'project_version': '1.0.0',
                        'target': 'esp32c3'}
        self.args = {
            'flash_settings': {'flash_mode': 'dio', 'flash_size': '4MB', 'flash_freq': '40m'},
            'extra_esptool_args': {'chip': 'esp32c3'},
            'flash_files': {'0x0': 'bootloader/bootloader.bin',
                            '0x8000': 'partition_table/partition-table.bin',
                            '0x10000': 'esp32_sync.bin'},
            'app': {'offset': '0x10000', 'file': 'esp32_sync.bin'},
        }
        for offset, name in self.args['flash_files'].items():
            path = self.build / name
            path.parent.mkdir(exist_ok=True)
            path.write_bytes(f'image at {offset}'.encode())
        (self.build / 'config').mkdir()
        (self.build / 'pps-disassembly.txt').write_text('IRAM checks passed')
        self.save_metadata()

    def save_metadata(self):
        for path, data in [('config/sdkconfig.json', self.config),
                           ('project_description.json', self.project),
                           ('flasher_args.json', self.args)]:
            (self.build / path).write_text(json.dumps(data))

    def merge(self, command, *, check):
        self.assertTrue(check)
        self.assertEqual(command[1:6], ['-m', 'esptool', '--chip', 'esp32c3', 'merge_bin'])
        # Settings come from this build, rather than hardcoded production values.
        self.assertIn('--flash_freq', command)
        self.assertEqual(command[command.index('--flash_freq') + 1], '40m')
        output = pathlib.Path(command[command.index('-o') + 1])
        output.write_bytes(b'merged fixture')

    def package(self, diagnostic=False):
        with mock.patch.object(packager.subprocess, 'run', side_effect=self.merge) as merger:
            packager.package(self.build, self.dest, diagnostic, "core")
            merger.assert_called_once()
        return json.loads((self.dest / 'manifest.json').read_text())

    def assert_intact(self, before):
        after = {path.relative_to(self.dest): path.read_bytes()
                 for path in self.dest.rglob('*') if path.is_file()}
        self.assertEqual(after, before)

    def test_production_manifest_images_and_flash_settings(self):
        manifest = self.package()
        self.assertEqual(manifest['project'], 'esp32_sync')
        self.assertEqual(manifest['wifi_tx_power_requested_qdbm'], 34)
        self.assertEqual(manifest['hardware_acceptance'], 'NOT_RUN')
        self.assertEqual(len(manifest['files']), 4)
        for entry in manifest['files']:
            self.assertEqual(entry['sha256'], hashlib.sha256((self.dest / entry['file']).read_bytes()).hexdigest())
        self.assertTrue(manifest['files'][-1]['overwrites_nvs'])
        self.assertEqual(json.loads((self.dest / 'sdkconfig.json').read_text()), self.config)
        self.assertTrue((self.dest / 'pps-disassembly.txt').exists())
        self.assertIn('--flash_freq 40m', (self.dest / 'flash_args').read_text())
        self.assertNotIn('bootloader/', (self.dest / 'flasher_args.json').read_text())

    def test_probe_has_separate_identity_and_no_pps_requirement(self):
        self.project['project_name'] = 'esp32_sync_ap_probe'
        self.args['flash_files']['0x10000'] = 'esp32_sync_ap_probe.bin'
        self.args['app']['file'] = 'esp32_sync_ap_probe.bin'
        (self.build / 'esp32_sync_ap_probe.bin').write_bytes(b'probe')
        (self.build / 'pps-disassembly.txt').unlink()
        self.config['SYNC_WIFI_TX_POWER_QDBM'] = 60
        self.save_metadata()
        manifest = self.package(diagnostic=True)
        self.assertEqual(manifest['profile'], 'ap-probe')
        self.assertEqual(manifest['wifi_tx_power_requested_qdbm'], 60)
        self.assertTrue((self.dest / 'esp32-sync-ap-probe-merged.bin').exists())
        self.assertFalse((self.dest / 'esp32-sync-merged.bin').exists())
        self.assertFalse((self.dest / 'pps-disassembly.txt').exists())

    def test_old_or_invalid_compiled_config_writes_nothing(self):
        for value in (None, True, '34', 7, 81):
            with self.subTest(value=value):
                self.config = {} if value is None else {'SYNC_WIFI_TX_POWER_QDBM': value}
                self.save_metadata()
                with self.assertRaisesRegex(ValueError, 'rebuild firmware'):
                    packager.package(self.build, self.dest, False, "core")
                self.assertFalse(self.dest.exists())

    def test_invalid_rebuild_and_merge_failure_preserve_existing_package(self):
        self.package()
        before = {path.relative_to(self.dest): path.read_bytes()
                  for path in self.dest.rglob('*') if path.is_file()}
        self.config = {}
        self.save_metadata()
        with self.assertRaises(ValueError):
            packager.package(self.build, self.dest, False, "core")
        self.assert_intact(before)
        self.config = {'SYNC_WIFI_TX_POWER_QDBM': 34, 'SYNC_BOARD_CORE': True}
        self.save_metadata()
        with mock.patch.object(packager.subprocess, 'run', side_effect=subprocess.CalledProcessError(1, 'esptool')):
            with self.assertRaises(subprocess.CalledProcessError):
                packager.package(self.build, self.dest, False, "core")
        self.assert_intact(before)

    def test_flash_preflight(self):
        self.package()
        verifier = SCRIPT.with_name('verify_package.py')
        def check(board):
            return subprocess.run(['python3', verifier, self.dest, board, 'production'],
                                  capture_output=True, text=True)
        self.assertEqual(check('core').returncode, 0)
        self.assertIn('Package rejected', check('supermini').stderr)
        (self.dest / 'esp32_sync.bin').write_bytes(b'changed')
        self.assertIn('checksum', check('core').stderr)

    def test_wrong_board_rejected(self):
        with self.assertRaisesRegex(ValueError, 'Compiled board'):
            packager.package(self.build, self.dest, False, 'supermini')
        self.assertFalse(self.dest.exists())

    def test_wrong_profile_and_target_rejected(self):
        with self.assertRaisesRegex(ValueError, 'Expected esp32_sync_ap_probe'):
            packager.package(self.build, self.dest, True, "core")
        self.project['target'] = 'esp32'
        self.save_metadata()
        with self.assertRaises(ValueError):
            packager.package(self.build, self.dest, False, "core")
        self.assertFalse(self.dest.exists())

    def test_production_requires_iram_report(self):
        (self.build / 'pps-disassembly.txt').unlink()
        with self.assertRaisesRegex(ValueError, 'PPS/IRAM'):
            packager.package(self.build, self.dest, False, "core")
        self.assertFalse(self.dest.exists())


if __name__ == '__main__':
    unittest.main()
