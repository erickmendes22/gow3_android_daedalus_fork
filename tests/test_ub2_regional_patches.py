# SPDX-License-Identifier: GPL-2.0-or-later
"""Synthetic relocated images only: test regional patch discovery and the launch plan."""
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest

ROOT=Path(__file__).resolve().parent.parent
SCRIPTS=ROOT/'scripts'
if SCRIPTS.is_dir(): sys.path.insert(0,str(SCRIPTS))
import patches
import launch_env
from unittest.mock import patch

XML=Path(__file__).resolve().parent/'God_of_War_III_Remastered.xml'
if not XML.is_file(): XML=ROOT/'patches/God_of_War_III_Remastered.xml'

# Nine independent signature sites from the existing resolution fixture, shifted
# independently to mimic a regional build. No proprietary executable is needed.
FRAGMENTS=[(0x140, '48 8d 75 a0 89 c7 e8 b9 9d 0f 00 41 c7 45 0c 80 07 00 00'
                ' 41 c7 45 10 38 04 00 00 66 41 c7 45 14 80 07 66 41 c7 45 16 38 04'),
           (0x300, 'c7 04 24 38 04 00 00 48 8d 3d 42 e6 28 00'
                ' 41 b9 80 07 00 00 4c 89 f9 4d 89 e0 e8 21 01 00 00'),
           (0x500, 'bf 00 01 00 00 b9 80 07 00 00 41 b8 38 04 00 00'),
           (0x700, '83 bb 80 01 00 00 00 74 28 4c 8d 7d a8'),
           (0x900, '00 00 00 43 00 00 80 3f 00 00 00 50 00 00 00 00 00 04 00 00'),
           (0xb00, '00 00 00 00 0a e0 f2 00 c0 03 00 00 1c 02 00 00 01 00 00 00 00 00 00 00')]

def sample():
    image=bytearray(b'\xcc'*0x2000)
    for at,raw in FRAGMENTS:
        data=bytes.fromhex(raw)
        image[at:at+len(data)]=data
    return image

def elf(image):
    # Minimal ELF program table, consumed by the patch compiler after the
    # Android native preparer has validated the real executable.
    data=bytearray(0x1000)
    struct.pack_into('<16sHHIQQQIHHHHHH',data,0,b'\x7fELF\x02\x01\x01',2,62,1,0,64,0,0,64,56,1,64,0,0)
    struct.pack_into('<IIQQQQQQ',data,64,1,5,0x1000,0,0,len(image),len(image),0x1000)
    return bytes(data)+bytes(image)

class RegionalDiscovery(unittest.TestCase):
    def test_shifted_geometry_and_half_resolution(self):
        image=sample(); spans=[(0,len(image))]
        for res in ('426x240','640x360','752x424','854x480','960x540','1280x720'):
            with self.subTest(res=res):
                writes,proof=patches.android_native_resolution_writes(XML,image,spans,'a'*64,res,
                    ['Resolution Patch - 720p'],allow_regional=True,signature_segments=spans)
                self.assertEqual(len(writes),10)
                self.assertEqual(proof['discovery'],'local-signatures')
                self.assertEqual(proof['render'],res)
                w,h=map(int,res.split('x'))
                self.assertEqual(int.from_bytes(writes[0x14f],'little'),w)
                self.assertEqual(int.from_bytes(writes[0xb08],'little'),w//2)
                self.assertEqual(int.from_bytes(writes[0xb0c],'little'),h//2)
    def test_ambiguous_missing_and_bad_operand_fail(self):
        image=sample(); spans=[(0,len(image))]
        for change in ('duplicate','changed'):
            bad=bytearray(image)
            if change=='duplicate': bad[0x1000:0x102b]=image[0x140:0x16b]
            else: bad[0x14f]^=1
            with self.assertRaises(ValueError):
                patches.android_native_resolution_writes(XML,bad,spans,'a'*64,'640x360',
                    ['Resolution Patch - 720p'],allow_regional=True,signature_segments=spans)
    def test_alternate_short_branch_retains_target(self):
        image=sample(); spans=[(0,len(image))]
        writes=patches.compile_patches(XML,['Disable Dynamic Shadows'],'01.02',spans,image,
                                      signature_segments=spans)
        self.assertEqual(writes,[(0x707,b'\xeb\x28')])
        image[0xe00:0xe0d]=image[0x700:0x70d]
        with self.assertRaises(ValueError):
            patches.compile_patches(XML,['Disable Dynamic Shadows'],'01.02',spans,image,
                                    signature_segments=spans)
        # The same bytes outside a file-backed segment are not valid evidence.
        self.assertEqual(patches.compile_patches(XML,['Disable Dynamic Shadows'],'01.02',spans,image,
                                    signature_segments=[(0,0xd00)],skipped={}),[(0x707,b'\xeb\x28')])
        self.assertEqual(patches.compile_patches(XML,['Disable Dynamic Shadows'],'01.02',spans,image,
                                    signature_segments=[(0,0x700)],skipped={}),[])
    def test_launch_resolves_real_selection_and_report(self):
        with tempfile.TemporaryDirectory() as t:
            d=Path(t); game=d/'game'; game.mkdir(); out=d/'out'; out.mkdir()
            config=d/'gow3.ini'; config.write_text('render_resolution=360p\nengine_fps=60\n'
                'disable_dynamic_shadows=1\npatch_startup_black_screen=0\npatch_skip_video=0\n')
            (out/'eboot.elf').write_bytes(elf(sample()))
            identity={'title_id':'CUSA01715','app_version':'01.00','eboot_sha256':'4'*64,
                      'reason':'unsupported-app-version','supported':True,'eboot_matches':None}
            profile=({'CUSA01715'},XML,'01.02','God of War III')
            with patch.object(patches,'patch_profile_status',return_value=identity), \
                 patch.object(patches,'game_profile_for',return_value=profile):
                plan=launch_env.derive(game,config,d/'state.json',{'GOW3_ANDROID_PORT':'1',
                      'GOW3_DEVICE_MEM_MB':'16000'},regional_out=out)
            status=json.loads((out/'patch_status.json').read_text())
            self.assertIn('Resolution Patch - 720p',plan['patch_names'])
            self.assertIn('Disable Dynamic Shadows',plan['patch_names'])
            self.assertEqual(plan['updates']['GOW3_PATCH_INPUT_RES'],'640x360')
            self.assertEqual(status['app_version'],'01.00')
            self.assertEqual(len(status['resolved_sites']['Resolution Patch - 720p']),11)
            self.assertTrue((out/'patches.bin').read_bytes().startswith(b'G3PATCH2'))
    def test_failed_direct_never_reports_requested_pixels(self):
        with tempfile.TemporaryDirectory() as t:
            d=Path(t); game=d/'game'; game.mkdir(); out=d/'out'; out.mkdir()
            config=d/'gow3.ini'; config.write_text('render_resolution=360p\nengine_fps=60\n')
            image=sample(); image[0x14f]^=1
            (out/'eboot.elf').write_bytes(elf(image))
            identity={'title_id':'CUSA01715','app_version':'01.00','eboot_sha256':'4'*64,
                      'reason':'unsupported-app-version','supported':True,'eboot_matches':None}
            profile=({'CUSA01715'},XML,'01.02','God of War III')
            with patch.object(patches,'patch_profile_status',return_value=identity), \
                 patch.object(patches,'game_profile_for',return_value=profile):
                plan=launch_env.derive(game,config,d/'state.json',{'GOW3_ANDROID_PORT':'1',
                      'GOW3_DEVICE_MEM_MB':'16000'},regional_out=out)
            status=json.loads((out/'patch_status.json').read_text())
            self.assertNotIn('Resolution Patch - 720p',plan['patch_names'])
            self.assertNotIn('GOW3_PATCH_INPUT_RES',plan['updates'])
            self.assertIn('Resolution Patch - 720p',status['skipped'])
            self.assertIn('Bug Fix - Texture Corruption Fix',status['applied'])
            self.assertIsNone(status['android_native_resolution'])

if __name__=='__main__': unittest.main()
