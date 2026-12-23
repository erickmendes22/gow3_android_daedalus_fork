import itertools
import os
from pathlib import Path
import struct
import unittest
from scripts import gow2018 as g

class Profile(unittest.TestCase):
    def test_options(self):
        for fps,mode,low,fog,shadows in itertools.product(('30','60'),('native','720p','540p','360p'),('0','1'),('0','1'),('all','sun','off')):
            writes=list(g.plan(fps,mode,low,fog,shadows))
            self.assertEqual(len(writes), 1+3*int(fog)+(shadows!='all')+(fps=='60')+8*(mode!='native')+2*int(low)+4*(mode=='720p'))
            self.assertEqual(writes[0],(0xcd70d,struct.pack('<Q',0xfaaaa00000),struct.pack('<Q',0x4f80000000)))
            used=set()
            for at,old,new in writes:
                self.assertEqual(len(old),len(new))
                self.assertNotEqual(old,new)
                data=range(at,at+len(old))
                self.assertTrue(used.isdisjoint(data))
                used.update(data)
            self.assertEqual(g.SITE in used,fps=='60')
    def test_invalid(self):
        for values in [('120','native','0'),('30','4K','0'),('30','native','2')]:
            with self.assertRaises(ValueError):
                list(g.plan(*values))
        with self.assertRaises(ValueError):
            g.verify(Path(__file__))

    def test_low_load_mode_skips_compute_and_dof_passes(self):
        writes = dict((at, new) for at, _old, new in
                      g.plan('30', '540p', '0', '1', 'sun',
                             'auto', '0', '0', '0'))
        self.assertEqual(writes[0x315d68], bytes.fromhex('c605d138180200'))
        self.assertEqual(writes[0x34749c], bytes.fromhex('31c090'))
        self.assertEqual(writes[0x345b7d], bytes.fromhex('6690'))

    @unittest.skipUnless(os.getenv('GOW2018_GAME'),'requires local game and prepared directory')
    def test_actual_files(self):
        game=Path(os.environ['GOW2018_GAME'])
        out=Path(os.environ['GOW2018_OUT'])
        for args in itertools.product(('30','60'),('native','720p','540p','360p'),('0','1'),('0','1'),('all','sun','off')):
            g.build(game,out,*args)
            data=(out/'patches.bin').read_bytes()
            magic,base,count=struct.unpack_from('<8sQQ',data)
            self.assertEqual((magic,base,count),(b'G3PATCH2',0,len(list(g.plan(*args)))))
            pos=24
            for at,old,new in g.plan(*args):
                self.assertEqual(struct.unpack_from('<QQ',data,pos),(at,len(new)))
                pos+=16
                self.assertEqual(data[pos:pos+len(new)],new)
                pos+=len(new)
            self.assertEqual(pos,len(data))
