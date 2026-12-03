"""Tests the Windows Steam connection with fake API DLLs, no game.

Set LLVM_MINGW to the llvm-mingw folder, then run:
    python tests/tools/steam_test.py -v
No test connects to Steam or adds playtime.
"""

import os
import pathlib
import shutil
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[2]


@unittest.skipUnless(os.name == 'nt', 'Windows Steam integration')
class SteamTest(unittest.TestCase):
    """Exercises library loading, settings, and the connection lifecycle."""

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
                            '-D_CRT_SECURE_NO_WARNINGS', *flags,
                            *sources, '-o', str(output)], cwd=ROOT, check=True)

        build(cls.runner, ['tests/tools/steam_driver.c',
                           'platforms/windows/steam_win.c',
                           'tests/tools/steam_find_test.c'])
        build(cls.stub, ['tests/tools/steam_driver.c', 'host/steam.c'],
              ['-DFFXI_UWP'])
        for name, flags in [('flat', []),
                            ('legacy', ['-DXI_STEAM_TEST_LEGACY']),
                            ('missing', ['-DXI_STEAM_TEST_MISSING'])]:
            build(cls.folder / (name + '.dll'), ['tests/tools/steam_fake.c'],
                  ['-shared', *flags])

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

    def run_host(self, expected, args=(), runner=None):
        result = subprocess.run([str(runner or self.runner), *args],
                                cwd=ROOT, env=self.env, capture_output=True,
                                text=True, encoding='utf-8', timeout=10,
                                check=False)
        self.assertEqual(expected, result.returncode, result.stderr)
        return result.stderr

    def configure(self, library='flat'):
        self.env.update(FFXI_STEAM_APP_ID='230330',
                        FFXI_STEAM_API=str(self.folder / (library + '.dll')))

    def events(self):
        return self.log.read_text().splitlines() if self.log.exists() else []

    def test_disabled(self):
        self.run_host(1)
        self.assertEqual([], self.events())

    def test_flat_and_legacy_lifecycle(self):
        for library in ('flat', 'legacy'):
            with self.subTest(library=library):
                self.log.unlink(missing_ok=True)
                self.configure(library)
                self.run_host(0)
                self.assertEqual(['init', 'callbacks', 'shutdown'],
                                 self.events())

    def test_ini_and_environment_override(self):
        self.ini.write_text('[Steam]\nAppId=230330\nApiLibrary=' +
                            str(self.folder / 'flat.dll') + '\n',
                            encoding='utf-16')
        self.run_host(0)
        self.env['FFXI_STEAM_APP_ID'] = '0'
        self.log.unlink()
        self.run_host(1)
        self.assertEqual([], self.events())

    def test_library_failures(self):
        self.configure()
        for path in ('relative.dll', str(self.folder / 'absent.dll'),
                     str(self.folder / 'missing.dll')):
            with self.subTest(path=path):
                self.env['FFXI_STEAM_API'] = path
                self.run_host(1)
                self.assertEqual([], self.events())

    def install_api(self, root, folder, library='flat'):
        destination = root / 'steamapps/common' / folder / 'steam_api64.dll'
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(self.folder / (library + '.dll'), destination)
        return destination

    def test_discovery_beside_host(self):
        self.env['FFXI_STEAM_APP_ID'] = '230330'
        destination = self.folder / 'steam_api64.dll'
        shutil.copyfile(self.folder / 'flat.dll', destination)
        self.addCleanup(destination.unlink)
        self.assertIn(str(destination), self.run_host(0))
        self.assertEqual(['init', 'callbacks', 'shutdown'], self.events())

    def test_discovery_skips_incompatible_library(self):
        self.env['FFXI_STEAM_APP_ID'] = '230330'
        self.install_api(self.steam, 'Game', 'missing')
        selected = self.install_api(self.steam, 'Game/bin/win64', 'legacy')
        self.assertIn(str(selected), self.run_host(0))
        self.assertEqual(['init', 'callbacks', 'shutdown'], self.events())

    def test_discovery_machine_registry(self):
        self.env.update(FFXI_STEAM_APP_ID='230330', XI_STEAM_TEST_HKLM='1')
        selected = self.install_api(self.steam, 'Game')
        self.assertIn(str(selected), self.run_host(0))

    def test_discovery_skips_unloadable_library(self):
        self.env['FFXI_STEAM_APP_ID'] = '230330'
        broken = self.install_api(self.steam, 'Game')
        broken.write_bytes(b'not a Windows DLL')
        selected = self.install_api(self.steam, 'Game/bin')
        self.assertIn(str(selected), self.run_host(0))
        self.assertEqual(['init', 'callbacks', 'shutdown'], self.events())

    def test_discovery_skips_junctions(self):
        # Junctions need no administrator rights, unlike Windows symlinks.
        import _winapi  # pylint: disable=import-outside-toplevel
        self.env['FFXI_STEAM_APP_ID'] = '230330'
        other = pathlib.Path(self.discovery.name) / 'Other'
        selected = self.install_api(other, 'Game')
        common = self.steam / 'steamapps/common'
        common.mkdir(parents=True)
        _winapi.CreateJunction(str(selected.parent), str(common / 'linked'))
        self.run_host(1)
        self.assertEqual([], self.events())

    def test_discovery_other_libraries(self):
        self.env['FFXI_STEAM_APP_ID'] = '230330'
        other = pathlib.Path(self.discovery.name) / 'Other library \u00e9'
        selected = self.install_api(other, 'Game/bin')
        steamapps = self.steam / 'steamapps'
        steamapps.mkdir()
        escaped = str(other).replace('\\', '\\\\')
        for entry in ('"1" { "path" "' + escaped + '" "apps" { "1" "2" } }',
                      '"1" "' + escaped + '"'):
            with self.subTest(entry=entry):
                self.log.unlink(missing_ok=True)
                (steamapps / 'libraryfolders.vdf').write_text(
                    '\ufeff"libraryfolders" { // library list\n' + entry + '}',
                    encoding='utf-8')
                self.assertIn(str(selected), self.run_host(0))
                self.assertEqual(['init', 'callbacks', 'shutdown'],
                                 self.events())

    def test_discovery_does_not_override_explicit_path(self):
        self.configure('missing')
        self.install_api(self.steam, 'Game')
        self.run_host(1)
        self.assertEqual([], self.events())

    def test_discovery_missing_or_malformed(self):
        self.env['FFXI_STEAM_APP_ID'] = '230330'
        steamapps = self.steam / 'steamapps'
        steamapps.mkdir()
        for content in ('', '"libraryfolders" { "1" { "path" "unfinished',
                        '"libraryfolders" { "1" "relative" }'):
            with self.subTest(content=content):
                (steamapps / 'libraryfolders.vdf').write_text(content)
                self.assertIn('no compatible API DLL', self.run_host(1))
                self.assertEqual([], self.events())

    def test_discovery_depth_limit(self):
        self.env['FFXI_STEAM_APP_ID'] = '230330'
        self.install_api(self.steam, '/'.join(['deep'] * 10))
        self.run_host(1)
        self.assertEqual([], self.events())

    def test_wrong_requested_app(self):
        self.configure()
        self.env['FFXI_STEAM_APP_ID'] = '480'
        self.run_host(1)
        self.assertEqual([], self.events())

    def test_initialization_failure(self):
        self.configure()
        self.env['XI_STEAM_TEST_FAIL'] = '1'
        self.assertIn('fixture rejected', self.run_host(1))
        self.assertEqual(['init'], self.events())

    def test_rejected_session_shuts_down(self):
        for key in ('XI_STEAM_TEST_WRONG_APP', 'XI_STEAM_TEST_UNOWNED'):
            with self.subTest(reason=key):
                self.log.unlink(missing_ok=True)
                self.configure()
                self.env[key] = '1'
                self.run_host(1)
                self.assertEqual(['init', 'shutdown'], self.events())
                del self.env[key]

    def test_probe_duration(self):
        for duration in ('0', '301', '-1', 'bad'):
            self.run_host(2, [duration])
        self.assertEqual([], self.events())

    def test_unsupported_platform_stub(self):
        self.run_host(2, ['1'], self.stub)


if __name__ == '__main__':
    unittest.main()
