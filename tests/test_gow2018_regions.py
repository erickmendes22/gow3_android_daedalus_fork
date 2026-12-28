"""Synthetic SFO, linked header, bindings and sparse images. No game data required."""
from contextlib import redirect_stdout
from hashlib import sha256
from io import StringIO
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
from unittest.mock import patch
from scripts import gow2018 as g

ROOT = Path(__file__).resolve().parents[1]


def metadata(folder, title, version):
    fields = {'TITLE_ID': title, 'APP_VER': version}
    keys, values, rows = bytearray(), bytearray(), bytearray()
    for key, value in fields.items():
        size = len(value) + 1
        rows.extend(struct.pack('<HHIII', len(keys), 0x204, size, size, len(values)))
        keys.extend(key.encode() + bytes(1))
        values.extend(value.encode() + bytes(1))
    header = struct.pack('<4sIIII', b'\0PSF', 0x101, 52, 52+len(keys), 2)
    (folder/'sce_sys').mkdir(exist_ok=True)
    (folder/'sce_sys/param.sfo').write_bytes(header + rows + keys + values)


def images(folder):
    names = [nid + lib for nid in (b'tIhsqj0qsFE', b'gQX+4GDQjpM')
             for lib in (b'#libc', b'#libSceLibcInternal')]
    names.append(b'CBiu4mCE1DA#libSceVideoOut')
    size = 0x1010000
    header = struct.pack('<8s12Q', b'G3PROBE5', size, 0x19c0, 0, 1, 5, *([0]*7))
    header += struct.pack('<Q', 4)
    header += b''.join(struct.pack('<3Q', i, 1+i//2, 1) for i in range(4))
    header += b''.join(struct.pack('128s', n) for n in names)
    plt = g.SITE + 5 + struct.unpack('<i', g.CALL[1:])[0]
    header += struct.pack('<4Q', plt+6, 1, 4, 0)
    for filename, prefix in [('boot-linked.bin', header), ('eboot.elf', bytes(0x4000))]:
        with (folder/filename).open('wb') as f:
            f.write(prefix)
            f.truncate(len(prefix)+size)
            f.seek(len(prefix)+plt)
            f.write(b'\xff\x25'+bytes(4))
            for at, old in g.patch_catalog().items():
                f.seek(len(prefix)+at)
                f.write(old)
    return len(header)


class Regions(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.d = Path(tmp.name)
        self.target = self.d/'patches.bin'
        self.sha = sha256(b'fixture').hexdigest()
        (self.d/'eboot.bin').write_bytes(b'fixture')
        metadata(self.d, 'CUSA07412', '01.35')
        self.start = images(self.d)
        self.log = StringIO()
        output = redirect_stdout(self.log)
        output.__enter__()
        self.addCleanup(output.__exit__, None, None, None)

    def launch(self):
        g.build(self.d, self.d, '60', '720p', '1', '1', 'sun', model='1')

    def test_eu_and_reference_same_output(self):
        outputs = set()
        for title in g.EU_TITLES:
            metadata(self.d, title, '01.35')
            self.launch()
            outputs.add(self.target.read_bytes())
            self.assertIn(title+' 01.35 verified', self.log.getvalue())
        metadata(self.d, 'CUSA07408', '01.35')
        with patch.object(g, 'SHA', self.sha):
            self.launch()
        self.assertEqual(outputs, {self.target.read_bytes()})
        self.assertEqual(self.target.read_bytes()[:8], b'G3PATCH2')

    def test_base_install_only_and_foreign_versions(self):
        for title, ver in [(t, '01.00') for t in g.TITLES] + [
                ('CUSA00000','01.35'), ('CUSA07410','01.34'), ('CUSA07411','1.00')]:
            metadata(self.d, title, ver)
            self.target.write_bytes(b'stale')
            with self.assertRaises(ValueError):
                self.launch()
            self.assertFalse(self.target.exists())

    def test_missing_metadata(self):
        (self.d/'sce_sys/param.sfo').unlink()
        with self.assertRaisesRegex(ValueError, 'TITLE_ID'):
            self.launch()

    def test_us_hash_still_required(self):
        metadata(self.d, 'CUSA07408', '01.35')
        with self.assertRaisesRegex(ValueError, 'SHA-256'):
            self.launch()

    def test_inactive_sites_and_multiple_failures(self):
        self.launch()
        for name, base, addr in [('boot-linked.bin', self.start, 0x31a150),
                                 ('eboot.elf', 0x4000, 0x420e5d)]:
            with (self.d/name).open('r+b') as f:
                f.seek(base+addr)
                f.write(b'\xff')
        with self.assertRaisesRegex(ValueError, 'No patches'):
            self.launch()
        self.assertFalse(self.target.exists())
        self.assertIn('image=linked selected=0', self.log.getvalue())
        self.assertIn('image=elf selected=1', self.log.getvalue())
        self.assertIn('blocking=2', self.log.getvalue())

    def test_wrong_link_entry(self):
        with (self.d/'boot-linked.bin').open('r+b') as f:
            f.seek(16)
            f.write(bytes(8))
        with self.assertRaisesRegex(ValueError, 'Wrong linked'):
            self.launch()
        self.assertFalse(self.target.exists())

    def test_effective_update(self):
        base = self.d/'base'
        update = self.d/'update'
        base.mkdir()
        update.mkdir()
        metadata(base, 'CUSA07410', '01.00')
        (update/'eboot.bin').touch()
        cmd = ['python3', ROOT/'scripts/game_update.py', 'view', base, update, self.d]
        metadata(update, 'CUSA07412', '01.35')
        self.assertNotEqual(subprocess.run(cmd, capture_output=True).returncode, 0)
        metadata(update, 'CUSA07410', '01.35')
        view = subprocess.check_output(cmd, text=True).strip()
        result = subprocess.check_output(['python3', ROOT/'scripts/gow2018.py',
                                          '--check-version', view, self.d], text=True)
        self.assertIn("CUSA07410 APP_VER='01.35'", result)

    def test_launcher_contract(self):
        src = (ROOT/'android-launcher/app/src/main/java/com/gow3/android/data/PkgInstallManager.kt').read_text()
        for title in g.TITLES:
            self.assertIn('"'+title+'"', src)
        self.assertNotIn('^CUSA07408$', src)
        self.assertLess(src.index('if (baseTitle != title)'), src.index('mutableListOf("extract"'))
        self.assertIn('readText(file, "APP_VER")', src)
        self.assertIn('"01.00", "1.00"', src)

    def test_07410_136_merged_and_separate(self):
        metadata(self.d, 'CUSA07410', '01.35')
        self.launch()
        baseline = self.target.read_bytes()
        for ver in ('01.36', '1.36'):
            metadata(self.d, 'CUSA07410', ver)
            self.launch()
            self.assertEqual(self.target.read_bytes(), baseline)
            self.assertIn('CUSA07410 01.36 verified', self.log.getvalue())
        base, update = self.d/'base', self.d/'update'
        base.mkdir()
        update.mkdir()
        metadata(base, 'CUSA07410', '01.00')
        metadata(update, 'CUSA07410', '01.36')
        (base/'eboot.bin').write_bytes(b'base')
        (update/'eboot.bin').write_bytes(b'fixture')
        view = Path(subprocess.check_output(['python3', ROOT/'scripts/game_update.py',
                                             'view', base, update, self.d], text=True).strip())
        self.assertEqual((view/'eboot.bin').read_bytes(), b'fixture')
        g.build(view, self.d, '60', '720p', '1', '1', 'sun', model='1')
        self.assertEqual(self.target.read_bytes(), baseline)
        self.assertEqual((base/'eboot.bin').read_bytes(), b'base')

    def test_136_wrong_title_or_mismatched_binary(self):
        for title in g.TITLES - {'CUSA07410'}:
            metadata(self.d, title, '01.36')
            with self.assertRaises(ValueError):
                self.launch()
        metadata(self.d, 'CUSA07410', '01.36')
        self.launch()
        with (self.d/'eboot.elf').open('r+b') as f:
            f.seek(0x4000 + 0x31a150)
            f.write(b'\xff')
        with patch.object(g, 'SHA', self.sha), self.assertRaisesRegex(ValueError, 'No patches'):
            self.launch()
        self.assertFalse(self.target.exists())

class EU138(unittest.TestCase):
    def test_ui_binding_is_exact_and_confined(self):
        from io import BytesIO
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp)
            wad=root/'EXEC/WAD/ORBIS_LE/R_UI.WAD'
            wad.parent.mkdir(parents=True)
            with wad.open('wb') as f:
                f.truncate(26709248)
            block=bytes(0x190)
            image=BytesIO()
            image.seek(0x68c010)
            image.write(block)
            elf=BytesIO(bytes(0x4000)+image.getvalue())
            def invoke(title='CUSA07410',version='01.36',digest=g.EU138):
                return g.ui138(root,title,version,digest,image,0,elf)
            self.assertFalse(invoke())
            with patch.object(g,'UI138',sha256(wad.read_bytes()).hexdigest()), \
                 patch.object(g,'BINDING138',sha256(block).hexdigest()):
                self.assertFalse(invoke(title='CUSA07408'))
                self.assertFalse(invoke(version='01.35'))
                self.assertFalse(invoke(digest='other'))
                rows=invoke()
                self.assertEqual(len(rows),4)
                for pos,old,new in rows:
                    self.assertEqual(len(old),len(new))
                    self.assertTrue(0x68c010<=pos<pos+len(new)<=0x68c1a0)
                self.assertEqual(0x68c11e+struct.unpack('<i',rows[0][2][1:])[0],0x68c18a)
                self.assertEqual(0x68c199+struct.unpack('<i',rows[-1][2][11:15])[0],0x997ef0)
                elf.seek(0x68c010+0x4000)
                elf.write(b'x')
                with self.assertRaises(ValueError):
                    invoke()
