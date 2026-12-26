import unittest
import struct
from test_gow2018_surfaces import load

class R62(unittest.TestCase):
    def test_reflection_patch_isolated(self):
        plan=load().plan
        base=list(plan('60','720p','0','1','sun'))
        sites={0x10097e0+32*i for i in range(4)}
        for mode,dims in [('540p',(960,540)),('360p',(640,360)),('288p',(512,288))]:
            rows=list(plan('60','720p','0','1','sun',mode))
            self.assertEqual([r for r in rows if r[0] not in sites],[r for r in base if r[0] not in sites])
            for a,old,new in rows:
                if a in sites:
                    self.assertEqual(old,struct.pack('<II',1920,1080))
                    self.assertEqual(new,struct.pack('<II',*dims))
        for mode in ('native','540p','360p'):
            self.assertEqual(list(plan('60',mode,'0','1','sun','360p')),list(plan('60',mode,'0','1','sun')))
    def test_unknown_is_rejected(self):
        with self.assertRaises(ValueError):
            list(load().plan('60','720p','0','1','sun','bogus'))

    def test_native_ao_ssr_patches(self):
        plan=load().plan
        base=list(plan('60','720p','1','1','off'))
        for ao,ssr in [('1','1'),('1','0'),('0','1'),('0','0')]:
            rows=list(plan('60','720p','1','1','off','auto',ssr,ao))
            extra=[r for r in rows if r not in base]
            self.assertEqual([r for r in rows if r in base],base)
            expected=[]
            if ao=='0': expected.append((0x315d68,bytes.fromhex('c605d138180201'),bytes.fromhex('c605d138180200')))
            if ao=='0' or ssr=='0': expected.append((0x34749c,bytes.fromhex('8b4348'),bytes.fromhex('31c090')))
            self.assertEqual(extra,expected)
            for a,b in zip(sorted(rows),sorted(rows)[1:]):
                self.assertLessEqual(a[0]+len(a[2]),b[0])
        with self.assertRaises(ValueError):
            list(plan('60','720p','1','1','off','auto','2','1'))

    def test_camera_dof(self):
        plan=load().plan
        a=list(plan('60','720p','1','1','off','auto','1','1','1'))
        b=list(plan('60','720p','1','1','off','auto','1','1','0'))
        self.assertEqual([r for r in b if r not in a],[(0x345b7d,b'\x75\x06',b'\x66\x90')])
        self.assertEqual([r for r in b if r in a],a)
