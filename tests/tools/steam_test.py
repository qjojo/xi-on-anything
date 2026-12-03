"""Tests verified client discovery and helper isolation without real Steam.

Set LLVM_MINGW to the llvm-mingw folder, then run this file with -v.
Fixture executables link a separate hash-based trust implementation.
The production trust policy is also built and tested without executing input.
"""

import contextlib
import ctypes
import hashlib
import os
import pathlib
import shutil
import struct
import sys
import subprocess
import tempfile
import time
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[2]


@unittest.skipUnless(os.name == 'nt', 'Windows Steam integration')
class SteamTest(unittest.TestCase):
    """Exercises verification, discovery, ABI calls and process lifetimes."""

    @classmethod
    def setUpClass(cls):
        compiler_root = os.environ.get('LLVM_MINGW')
        compiler = (str(pathlib.Path(compiler_root) / 'bin/clang.exe')
                    if compiler_root else shutil.which('clang'))
        if not compiler:
            raise unittest.SkipTest('set LLVM_MINGW to the Windows toolchain')
        cls.temporary = tempfile.TemporaryDirectory(prefix='xi-steam-test-')
        cls.addClassCleanup(cls.temporary.cleanup)
        cls.folder = pathlib.Path(cls.temporary.name)
        cls.runner = cls.folder / 'steam-test.exe'
        cls.stub = cls.folder / 'steam-stub.exe'

        def build(output, sources, flags=()):
            subprocess.run([compiler, '-std=c11', '-Werror', '-Wall',
                            '-D_CRT_SECURE_NO_WARNINGS', *sources, *flags,
                            '-o', str(output)], cwd=ROOT, check=True)

        build(cls.stub, ['tests/tools/steam_driver.c', 'host/steam.c'],
              ['-DFFXI_UWP'])
        tier = cls.folder / 'tier0_s64.dll'
        tier_lib = cls.folder / 'tier0.a'
        standard = cls.folder / 'vstdlib_s64.dll'
        standard_lib = cls.folder / 'vstdlib.a'
        build(tier, ['tests/tools/steam_dependency.c'],
              ['-shared', '-Wl,--out-implib,' + str(tier_lib)])
        build(standard, ['tests/tools/steam_dependency.c'],
              ['-shared', '-DXI_STEAM_TEST_VSTDLIB', str(tier_lib),
               '-Wl,--out-implib,' + str(standard_lib)])
        for name, flags in [('client', []),
                            ('missing', ['-DXI_STEAM_TEST_MISSING_EXPORT'])]:
            build(cls.folder / (name + '.dll'), ['tests/tools/steam_fake.c'],
                  ['-shared', str(tier_lib), str(standard_lib), *flags])

        original = (cls.folder / 'client.dll').read_bytes()
        architecture = bytearray(original)
        offset = struct.unpack_from('<I', architecture, 0x3c)[0]
        struct.pack_into('<H', architecture, offset + 4, 0xaa64)
        (cls.folder / 'arm64.dll').write_bytes(architecture)
        unexpected = original.replace(b'vstdlib_s64.dll', b'outside_s64.dll')
        if unexpected == original:
            raise RuntimeError('dependency fixture import was not found')
        (cls.folder / 'unexpected.dll').write_bytes(unexpected)
        hashes = [hashlib.sha256(path.read_bytes()).hexdigest()
                  for path in cls.folder.glob('*.dll')]
        (cls.folder / 'fixture_hashes.h').write_text(
            'static const char *const fixture_hashes[] = {\n' +
            ','.join('"' + value + '"' for value in hashes) + '};\n',
            encoding='utf-8')
        sources = ['tests/tools/steam_driver.c',
                   'platforms/windows/steam_win.c',
                   'platforms/windows/steam_verify.c',
                   'platforms/windows/steam_client.c',
                   'platforms/windows/steam_process.c',
                   'tests/tools/steam_find_test.c']
        build(cls.runner, sources + ['tests/tools/steam_trust_test.c'],
              ['-lbcrypt', '-I', str(cls.folder)])
        cls.production = cls.folder / 'steam-production.exe'
        build(cls.production, sources + ['platforms/windows/steam_trust.c'],
              ['-lwintrust', '-lcrypt32'])
        cls.trust = cls.folder / 'steam-trust.exe'
        build(cls.trust, ['tests/tools/steam_trust_driver.c',
                          'platforms/windows/steam_trust.c'],
              ['-municode', '-lwintrust', '-lcrypt32'])

    def setUp(self):
        self.ini = self.folder / 'xi-steam.ini'
        self.ini.unlink(missing_ok=True)
        self.log = self.folder / 'calls.txt'
        self.log.unlink(missing_ok=True)
        self.env = {key: value for key, value in os.environ.items()
                    if not key.startswith(('FFXI_STEAM_', 'XI_STEAM_TEST_'))}
        self.env['XI_STEAM_TEST_LOG'] = str(self.log)
        self.discovery = tempfile.TemporaryDirectory(dir=self.folder)
        self.addCleanup(self.discovery.cleanup)
        self.steam = pathlib.Path(self.discovery.name) / 'Steam'
        self.steam.mkdir()
        self.env['XI_STEAM_TEST_ROOT'] = str(self.steam)
        self.marker = pathlib.Path(self.discovery.name) / 'loaded.txt'
        self.dependency_marker = self.marker.with_name('dependencies.txt')
        self.env['XI_STEAM_TEST_LOAD_MARKER'] = str(self.marker)
        self.env['XI_STEAM_TEST_DEP_MARKER'] = str(self.dependency_marker)

    def install(self, root=None, library='client'):
        root = root or self.steam
        root.mkdir(parents=True, exist_ok=True)
        for name in ('tier0_s64.dll', 'vstdlib_s64.dll'):
            shutil.copyfile(self.folder / name, root / name)
        shutil.copyfile(self.folder / (library + '.dll'),
                        root / 'steamclient64.dll')
        return root

    def configure(self):
        self.env['FFXI_STEAM_APP_ID'] = '230330'
        self.install()

    def run_host(self, expected, args=(), runner=None):
        result = subprocess.run([str(runner or self.runner), *args],
                                cwd=ROOT, env=self.env, capture_output=True,
                                text=True, encoding='utf-8', timeout=25,
                                check=False)
        self.assertEqual(expected, result.returncode, result.stderr)
        return result.stderr

    def events(self):
        return (self.log.read_text(encoding='utf-8').splitlines()
                if self.log.exists() else [])

    def assert_not_loaded(self):
        self.assertFalse(self.marker.exists())
        self.assertFalse(self.dependency_marker.exists())

    def test_disabled(self):
        self.install()
        self.run_host(1)
        self.assert_not_loaded()

    def test_lifecycle(self):
        self.configure()
        self.assertIn('ownership verified', self.run_host(0))
        events = self.events()
        self.assertEqual(['pipe', 'init'], events[:2])
        self.assertEqual(['release_user', 'release_pipe', 'shutdown'],
                         events[-3:])
        self.assertGreater(events.count('callbacks'), 0)
        self.assertEqual(events.count('callbacks'),
                         events.count('free_callback'))

    def test_ini_and_environment_override(self):
        self.install()
        self.ini.write_text('[Steam]\nAppId=230330\n', encoding='utf-16')
        self.run_host(0)
        self.env['FFXI_STEAM_APP_ID'] = '0'
        self.log.unlink()
        self.run_host(1)
        self.assertEqual([], self.events())

    def test_old_api_setting_cannot_select_code(self):
        self.configure()
        self.env['FFXI_STEAM_API'] = str(self.folder / 'missing.dll')
        self.run_host(0)

    def test_registry_machine_views(self):
        self.configure()
        del self.env['XI_STEAM_TEST_ROOT']
        for key in ('XI_STEAM_TEST_HKLM32', 'XI_STEAM_TEST_HKLM64'):
            with self.subTest(key=key):
                self.env[key] = str(self.steam)
                self.run_host(0)
                del self.env[key]

    def test_invalid_user_install_falls_back(self):
        self.configure()
        self.env['XI_STEAM_TEST_ROOT'] = str(self.steam / 'absent')
        self.env['XI_STEAM_TEST_HKLM32'] = str(self.steam)
        self.run_host(0)

    def test_registry_path_validation(self):
        self.configure()
        for path in ('relative', r'\\server\share', 'C:', 'C:' + 'x' * 32766):
            with self.subTest(path=path[:30]):
                self.env['XI_STEAM_TEST_ROOT'] = path
                self.run_host(1)
                self.assert_not_loaded()

    def test_unicode_installation(self):
        self.configure()
        other = self.install(pathlib.Path(self.discovery.name) / 'Steam \u00e9')
        self.env['XI_STEAM_TEST_ROOT'] = str(other)
        self.run_host(0)

    def test_directory_junction_resolves_and_locks_target(self):
        import _winapi  # pylint: disable=import-outside-toplevel
        self.configure()
        linked = pathlib.Path(self.discovery.name) / 'alias'
        _winapi.CreateJunction(str(self.steam), str(linked))
        self.env['XI_STEAM_TEST_ROOT'] = str(linked)
        self.run_host(0)

    def test_production_rejects_fixture_before_entry(self):
        self.configure()
        self.assertIn('Authenticode verification failed',
                      self.run_host(1, runner=self.production))
        self.assert_not_loaded()

    def test_production_rejects_other_publisher(self):
        signed = os.environ.get('XI_STEAM_TEST_OTHER_SIGNED', sys.executable)
        result = subprocess.run([str(self.trust), str(signed)],
                                capture_output=True, text=True,
                                encoding='utf-8', check=False, timeout=25)
        self.assertEqual(1, result.returncode, result.stderr)
        self.assertIn('certificate is not approved', result.stderr)

    def test_all_files_verified_before_any_entry(self):
        self.configure()
        for name in ('steamclient64.dll', 'tier0_s64.dll',
                         'vstdlib_s64.dll'):
            with self.subTest(name=name):
                self.install()
                path = self.steam / name
                path.write_bytes(path.read_bytes() + b'tampered')
                self.run_host(1)
                self.assert_not_loaded()

    def test_missing_dependencies(self):
        self.configure()
        for name in ('tier0_s64.dll', 'vstdlib_s64.dll'):
            with self.subTest(name=name):
                self.install()
                (self.steam / name).unlink()
                self.run_host(1)
                self.assert_not_loaded()

    def test_wrong_architecture(self):
        self.configure()
        self.install(library='arm64')
        self.run_host(1)
        self.assert_not_loaded()

    def test_unexpected_dependency_is_not_loaded_from_steam_folder(self):
        self.configure()
        self.install(library='unexpected')
        shutil.copyfile(self.folder / 'vstdlib_s64.dll',
                        self.steam / 'outside_s64.dll')
        self.assertIn('could not load', self.run_host(1))
        self.assertFalse(self.marker.exists())
        self.assertEqual(2, len(self.dependency_marker.read_text(
            encoding='utf-8').splitlines()))

    def test_missing_exports(self):
        self.configure()
        self.install(library='missing')
        self.assertIn('exports unavailable', self.run_host(1))

    def test_missing_interfaces(self):
        self.configure()
        for key in ('NO_CLIENT', 'NO_UTILS', 'NO_APPS'):
            with self.subTest(key=key):
                self.env['XI_STEAM_TEST_' + key] = '1'
                self.assertIn('unavailable', self.run_host(1))
                del self.env['XI_STEAM_TEST_' + key]

    def test_pipe_and_user_failures(self):
        self.configure()
        for key in ('NO_PIPE', 'FAIL'):
            with self.subTest(key=key):
                self.log.unlink(missing_ok=True)
                self.env['XI_STEAM_TEST_' + key] = '1'
                self.run_host(1)
                events = self.events()
                self.assertNotIn('release_user', events)
                self.assertEqual('shutdown', events[-1])
                self.assertEqual(key == 'FAIL', 'release_pipe' in events)
                del self.env['XI_STEAM_TEST_' + key]

    def test_rejected_session_releases_user_and_pipe(self):
        self.configure()
        for key in ('WRONG_APP', 'UNOWNED'):
            with self.subTest(key=key):
                self.log.unlink(missing_ok=True)
                self.env['XI_STEAM_TEST_' + key] = '1'
                self.assertIn('rejected session', self.run_host(1))
                self.assertEqual(['pipe', 'init', 'release_user',
                                  'release_pipe', 'shutdown'], self.events())
                del self.env['XI_STEAM_TEST_' + key]

    def test_disconnect_frees_callback_and_stops_tracking(self):
        self.configure()
        self.env['XI_STEAM_TEST_DISCONNECT'] = '1'
        self.assertIn('client disconnected', self.run_host(1))
        self.assertEqual(['free_callback', 'release_user', 'release_pipe',
                          'shutdown'], self.events()[-4:])

    def test_callback_flood_does_not_block_stop(self):
        self.configure()
        self.env['XI_STEAM_TEST_FLOOD'] = '1'
        self.run_host(0)
        self.assertEqual('shutdown', self.events()[-1])

    def test_helper_crashes_do_not_crash_host(self):
        self.configure()
        for point in ('init', 'callbacks'):
            with self.subTest(point=point):
                self.env['XI_STEAM_TEST_CRASH'] = point
                self.run_host(0, ['game'])
                self.assertTrue(self.marker.exists())

    def test_helper_hangs_are_bounded(self):
        self.configure()
        for point, limit in (('init', 18), ('callbacks', 8), ('shutdown', 5)):
            with self.subTest(point=point):
                self.env['XI_STEAM_TEST_HANG'] = point
                started = time.monotonic()
                self.run_host(1, ['10' if point == 'callbacks' else '1'])
                self.assertLess(time.monotonic() - started, limit)

    def test_signature_check_timeout_never_loads_code(self):
        self.configure()
        self.env['XI_STEAM_TEST_TRUST_HANG'] = '1'
        started = time.monotonic()
        self.assertIn('helper timed out', self.run_host(1))
        self.assertLess(time.monotonic() - started, 18)
        self.assert_not_loaded()

    @contextlib.contextmanager
    def running_probe(self):
        output = pathlib.Path(self.discovery.name) / 'probe.log'
        with output.open('w', encoding='utf-8') as log:
            kernel = ctypes.WinDLL('kernel32', use_last_error=True)
            kernel.OpenProcess.argtypes = [ctypes.c_ulong, ctypes.c_int,
                                           ctypes.c_ulong]
            kernel.OpenProcess.restype = ctypes.c_void_p
            kernel.WaitForSingleObject.argtypes = [ctypes.c_void_p,
                                                   ctypes.c_ulong]
            kernel.CloseHandle.argtypes = [ctypes.c_void_p]
            child = None
            with subprocess.Popen([str(self.runner), '30'], env=self.env,
                                  stdout=log, stderr=log) as parent:
                try:
                    deadline = time.monotonic() + 5
                    while (not self.marker.exists() or
                           not self.marker.read_text(encoding='utf-8')):
                        self.assertIsNone(parent.poll())
                        self.assertLess(time.monotonic(), deadline)
                        time.sleep(0.05)
                    child_pid = int(self.marker.read_text(encoding='utf-8'))
                    child = kernel.OpenProcess(0x100000, False, child_pid)
                    self.assertTrue(child)
                    yield parent, child_pid
                finally:
                    if parent.poll() is None:
                        parent.kill()
                    parent.wait(timeout=5)
                    if child:
                        try:
                            self.assertEqual(
                                0, kernel.WaitForSingleObject(child, 5000))
                        finally:
                            kernel.CloseHandle(child)

    def test_parent_exit_kills_helper(self):
        self.configure()
        kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        kernel.OpenProcess.argtypes = [ctypes.c_ulong, ctypes.c_int,
                                       ctypes.c_ulong]
        kernel.OpenProcess.restype = ctypes.c_void_p
        kernel.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
        kernel.CloseHandle.argtypes = [ctypes.c_void_p]
        with self.running_probe() as (parent, child_pid):
            self.assertNotEqual(parent.pid, child_pid)
            child = kernel.OpenProcess(0x100000, False, child_pid)
            self.assertTrue(child)
            try:
                parent.kill()
                parent.wait(timeout=5)
                self.assertEqual(0, kernel.WaitForSingleObject(child, 2000))
            finally:
                kernel.CloseHandle(child)

    def test_loaded_files_and_directory_cannot_be_replaced(self):
        self.configure()
        with self.running_probe():
            for name in ('steamclient64.dll', 'tier0_s64.dll',
                         'vstdlib_s64.dll'):
                with self.subTest(name=name):
                    loaded = self.steam / name
                    with self.assertRaises(PermissionError):
                        loaded.write_bytes(b'changed')
                    replacement = pathlib.Path(self.discovery.name) / 'new'
                    replacement.write_bytes(b'changed')
                    with self.assertRaises(PermissionError):
                        os.replace(replacement, loaded)
            with self.assertRaises(PermissionError):
                self.steam.rename(self.steam.with_name('moved'))

    def test_update_in_progress_disables_tracking(self):
        self.configure()
        kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        kernel.CreateFileW.argtypes = [ctypes.c_wchar_p, ctypes.c_ulong,
                                       ctypes.c_ulong, ctypes.c_void_p,
                                       ctypes.c_ulong, ctypes.c_ulong,
                                       ctypes.c_void_p]
        kernel.CreateFileW.restype = ctypes.c_void_p
        kernel.CloseHandle.argtypes = [ctypes.c_void_p]
        handle = kernel.CreateFileW(str(self.steam / 'tier0_s64.dll'),
                                    0x40000000, 3, None, 3, 0, None)
        self.assertNotEqual(ctypes.c_void_p(-1).value, handle)
        try:
            self.run_host(1)
            self.assert_not_loaded()
        finally:
            kernel.CloseHandle(handle)

    def test_wrong_requested_app(self):
        self.configure()
        self.env['FFXI_STEAM_APP_ID'] = '480'
        self.run_host(1)
        self.assert_not_loaded()

    def test_probe_duration(self):
        for duration in ('0', '301', '-1', 'bad'):
            self.run_host(2, [duration])
        self.assertEqual([], self.events())

    def test_unsupported_platform_stub(self):
        self.run_host(2, ['1'], self.stub)


if __name__ == '__main__':
    unittest.main()
