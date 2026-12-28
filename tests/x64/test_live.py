"""pntsetup live, on a made-up drive C:. Needs scripts/build_kernel_x64.sh to have built the program."""
import os
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

PNTSETUP = Path(__file__).resolve().parents[2] / 'build/linux-x64/pntsetup'
SYSTEM = '''ntdll.dll kernel32.dll KernelBase.dll user32.dll win32u.dll gdi32full.dll apisetschema.dll locale.nls lsass.exe
services.exe svchost.exe cmd.exe comctl32.dll'''.split()
CONTROLS = 'Windows/WinSxS/amd64_microsoft.windows.common-controls_6595b64144ccf1df_6.0.'
STRINGS = 'Windows/WinSxS/amd64_microsoft.windows.c..-controls.resources_6595b64144ccf1df_6.0.'
MENU = 'ProgramData/Microsoft/Windows/Start Menu/Programs/'


def program(machine):
    return b'MZ'.ljust(0x3C, b'\0') + struct.pack('<I4sH', 0x40, b'PE\0\0', machine) + bytes(64)


@unittest.skipUnless(PNTSETUP.exists(), 'pntsetup is not built')
class LiveTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.host, self.out = Path(self.folder.name, 'host'), Path(self.folder.name, 'out')
        self.out.mkdir()
        for name in SYSTEM:
            self.file('Windows/System32/' + name, program(0x8664))
        for name in ('SYSTEM', 'SOFTWARE', 'DEFAULT'):
            self.file('hives/' + name, b'regf saved ' + name.encode())
        self.file('Users/Default/NTUSER.DAT', b'regf user')

    def file(self, path, data=b'x'):
        p = self.host / path
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data)
        os.utime(p, (1_600_000_000, 1_600_000_000))
        return p

    def live(self, language='zh-CN'):
        r = subprocess.run([PNTSETUP, 'live', self.host, language, self.out], capture_output=True, text=True)
        self.said = r.stdout
        return r.returncode

    def has(self, path):
        return (self.out / path).exists()

    def test_what_is_taken(self):
        self.file('Windows/System32/config/SAM', b'secret')
        self.file('Windows/System32/config/SYSTEM', b'locked')
        self.file('Windows/System32/config/SECURITY', b'secret')
        self.file('Windows/System32/drivers/disk.sys')
        self.file('Windows/System32/drivers/etc/hosts')
        self.file('Windows/System32/DriverStore/big.dll')
        self.file('Windows/System32/zh-CN/user32.dll.mui')
        self.file('Windows/System32/fr-FR/user32.dll.mui')
        self.file('Windows/System32/wbem/Repository/OBJECTS.DATA')
        self.file('Windows/System32/wbem/cimwin32.mof')
        self.file('windows/unknown')  # another directory for Linux, not for what is looked up here
        self.file('Windows/Fonts/segoeui.ttf', b'font' * 1_000_000)
        self.file('Users/Alex/secret.txt')
        os.symlink('/etc', self.host / 'Windows/Fonts/link')
        self.assertEqual(self.live(), 0, self.said)
        config = self.out / 'Windows/System32/config'
        self.assertEqual((config / 'SYSTEM').read_bytes(), b'regf saved SYSTEM')
        self.assertEqual(sorted(p.name for p in config.iterdir()), ['DEFAULT', 'SOFTWARE', 'SYSTEM'])
        for path in ('Windows/System32/drivers/etc/hosts', 'Windows/System32/zh-CN/user32.dll.mui', 'Windows/System32/wbem/cimwin32.mof',
                     'Users/user/NTUSER.DAT', 'Users/Default/NTUSER.DAT', 'Users/user/Desktop', 'Windows/Temp'):
            self.assertTrue(self.has(path), path)
        for path in ('Windows/System32/drivers/disk.sys', 'Windows/System32/DriverStore', 'Windows/System32/fr-FR', 'Users/Alex',
                     'Windows/System32/wbem/Repository', 'Windows/Fonts/link'):
            self.assertFalse(self.has(path), path)
        font = self.out / 'Windows/Fonts/segoeui.ttf'
        self.assertEqual(font.read_bytes(), b'font' * 1_000_000)
        self.assertEqual(font.stat().st_mtime, 1_600_000_000)

    def test_newest_common_controls(self):
        for version in ('26100.999', '26100.4202', '26100.71'):
            self.file(CONTROLS + version + '_none_0/comctl32.dll', version.encode())
            self.file(STRINGS + version + '_zh-cn_0/comctl32.dll.mui', version.encode())
        self.file('Windows/System32/zh-CN/user32.dll.mui')
        self.assertEqual(self.live(), 0, self.said)
        self.assertEqual((self.out / 'Windows/System32/comctl32.dll').read_bytes(), b'26100.4202')
        self.assertEqual((self.out / 'Windows/System32/zh-CN/comctl32.dll.mui').read_bytes(), b'26100.4202')

    def test_a_folder_of_links(self):  # what dockernt.sh makes in WSL
        self.file(MENU + 'Paint.lnk', b'L\0C:\\Windows\\system32\\mspaint.exe\0')
        self.file('Program Files (x86)/Microsoft/Edge/Application/msedge.exe')
        self.file(CONTROLS + '26100.1_none_0/comctl32.dll', b'6')
        c, self.host = self.host, Path(self.folder.name, 'links')
        for folder in ('Users', 'ProgramData', 'Program Files (x86)'):
            (self.host / folder).mkdir(parents=True)
        for link in ('Windows', 'Users/Default', 'ProgramData/Microsoft', 'Program Files (x86)/Microsoft', 'hives'):
            (self.host / link).symlink_to(c / link)
        self.assertEqual(self.live(), 0, self.said)
        self.assertEqual((self.out / 'Windows/System32/comctl32.dll').read_bytes(), b'6')
        for path in ('Users/user/NTUSER.DAT', MENU + 'Paint.lnk', 'Windows/System32/config/SOFTWARE',
                     'Program Files (x86)/Microsoft/Edge/Application/msedge.exe'):
            self.assertTrue(self.has(path), path)

    def test_edge(self):
        edge = 'Program Files (x86)/Microsoft/Edge/Application/'
        for path in (edge + 'msedge.exe', edge + '150.0.1.2/msedge.dll', edge + '150.0.1.2/Installer/msedge.7z',
                     'Program Files (x86)/Microsoft/EdgeUpdate/update.exe', 'Program Files (x86)/Other/other.exe'):
            self.file(path)
        self.assertEqual(self.live(), 0, self.said)
        self.assertEqual(sorted(str(p.relative_to(self.out)) for p in (self.out / 'Program Files (x86)').rglob('*') if p.is_file()),
                         [edge + '150.0.1.2/msedge.dll', edge + 'msedge.exe'])

    def test_shortcuts(self):
        self.file(MENU + 'Notepad.lnk', b'L\0' + '%windir%\\system32\\notepad.exe'.encode('utf-16-le'))
        self.file(MENU + 'Paint.lnk', b'L\0C:\\Windows\\system32\\mspaint.exe\0')
        self.file(MENU + 'Chrome.lnk', b'L\0C:\\Program Files\\Google\\Chrome\\chrome.exe\0')
        self.file(MENU + 'Startup/Sync.lnk', b'L\0C:\\Windows\\sync.exe\0')
        self.assertEqual(self.live(), 0, self.said)
        self.assertEqual(sorted(p.name for p in (self.out / MENU).iterdir()), ['Notepad.lnk', 'Paint.lnk'])

    def test_a_language_windows_does_not_have(self):
        self.file('Windows/System32/en-US/user32.dll.mui')
        self.assertEqual(self.live('de-DE'), 0, self.said)
        self.assertIn('skipped the language de-DE', self.said)

    def test_refused(self):
        self.file('Windows/System32/ntdll.dll', program(0xAA64))
        self.assertEqual(self.live(), 1)
        self.assertIn('ARM64', self.said)
        self.file('Windows/System32/ntdll.dll', program(0x8664))
        (self.host / 'hives/SOFTWARE').unlink()
        self.assertEqual(self.live(), 1)
        self.assertIn('registry is missing', self.said)
        self.file('hives/SOFTWARE')
        (self.host / 'Windows/System32/lsass.exe').unlink()
        self.assertEqual(self.live(), 1)
        self.assertIn('lsass.exe', self.said)

    @unittest.skipIf(os.geteuid() == 0, 'root reads everything')
    def test_what_cannot_be_read(self):
        self.file('Windows/System32/odd.dll').chmod(0)
        self.assertEqual(self.live(), 0, self.said)
        self.assertIn('odd.dll: Permission denied', self.said)
        self.assertFalse(self.has('Windows/System32/odd.dll'))


if __name__ == '__main__':
    unittest.main()
