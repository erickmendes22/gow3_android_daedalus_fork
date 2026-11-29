"""Validate the standalone MSAA option without copying any game code."""
from paths import ROOT
import unittest
import patches
import xml.etree.ElementTree as ET

XML=ROOT/'patches/God_of_War_III_Remastered.xml'
class OptionalMsaa(unittest.TestCase):
    def test_single_sample_signature_and_atomic_rejection(self):
        meta=next(x for x in ET.parse(XML).getroot().iter('Metadata') if x.get('Name')=='Disable MSAA (1x)')
        self.assertEqual(meta.get('isEnabled'),'false')
        line=next(meta.iter('Line'))
        self.assertEqual(line.get('Value'),'9090')
        raw=bytes(v if v is not None else 0x42 for v in patches.parse_pattern(line.get('Pattern')))
        image=b'\xcc'*0x500+raw+b'\xcc'*0x500
        segments=[(0,len(image))]
        writes=patches.compile_patches(XML,['Disable MSAA (1x)'],'01.02',segments,image,
                                       signature_segments=segments)
        self.assertEqual(writes,[(0x50a,b'\x90\x90')])
        ambiguous=image+image
        skipped={}
        self.assertEqual(patches.compile_patches(XML,['Disable MSAA (1x)'],'01.02',
                        [(0,len(ambiguous))],ambiguous,skipped),[])
        self.assertIn('Disable MSAA (1x)',skipped)
    def test_matches_existing_8k_instruction_only(self):
        metas={m.get('Name'):m for m in ET.parse(XML).getroot().iter('Metadata')}
        a=next(metas['Disable MSAA (1x)'].iter('Line'))
        b=next(metas['Resolution Patch - 8K'].iter('Line'))
        self.assertEqual(a.attrib,b.attrib)
