import re
import struct
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path

MAIN = Path(__file__).resolve().parents[1] / 'android-launcher/app/src/main'
ANDROID = MAIN / 'java/com/gow3/android'
BRIDGE = MAIN / 'java/ro/cobrabm/fexdroid'


class NordicUI(unittest.TestCase):
    def test_resources(self):
        for file in MAIN.rglob('*.xml'):
            ET.parse(file)
        def names(folder):
            values = [node.attrib['name'] for node in
                      ET.parse(MAIN/'res'/folder/'strings.xml').iter('string')]
            self.assertEqual(len(values), len(set(values)))
            return set(values)
        default = names('values')
        self.assertFalse(default - names('values-pt-rBR'))
        drawable = {file.stem for file in (MAIN/'res').glob('drawable*/*')}
        for file in (MAIN/'java').rglob('*'):
            if file.suffix not in ('.java', '.kt'):
                continue
            for kind, valid in [('string', default), ('drawable', drawable)]:
                refs = set(re.findall(r'(?<!android\.)R\.' + kind + r'\.(\w+)', file.read_text()))
                self.assertFalse(refs - valid, (file, refs - valid))

    def test_art(self):
        assets = MAIN/'res/drawable-nodpi'
        controls = list(assets.glob('pad_*.png'))
        self.assertEqual(len(controls), 10)
        symbols = (BRIDGE/"PadSymbols.java").read_text()
        for key in ("r1", "square", "triangle", "touchpad"):
            self.assertIn('case "' + key + '":', symbols)
        self.assertIn("PadSymbols.make(KEYS[i])", (BRIDGE/"ActionPad.java").read_text())
        for asset in controls:
            data = asset.read_bytes()
            self.assertGreater(len(data), 2000, asset.name)
            self.assertEqual(struct.unpack('>II',data[16:24]),(192,192))
        for idx, width in enumerate((220,365,84)):
            data = (assets/f'nordic_hud{idx}.png').read_bytes()
            self.assertEqual(struct.unpack('>II',data[16:24]),(width*3,252))

    def test_locale_paths(self):
        self.assertIn('LanguageManager.gameLanguage(', (ANDROID/'MainActivity.kt').read_text())
        self.assertIn('LanguageManager.gameLanguage(', (BRIDGE/'UiText.java').read_text())
        self.assertIn('"CUSA07408" -> return "17"', (ANDROID/'data/GameSfo.kt').read_text())

    def test_mode_labels(self):
        expected = {'gow_gsr720q','gow_gsr720p','gow_gsr1080q','gow_gsr1080p'}
        expected.update('gow_fsr'+x for x in ('720q','720p','720b','720e','1080q','1080p'))
        for name in ['values','values-es','values-pt-rBR','values-zh-rCN']:
            keys = {x.attrib['name'] for x in ET.parse(MAIN/'res'/name/'strings.xml').iter('string')}
            self.assertEqual({k for k in keys if k.startswith(('gow_gsr','gow_fsr'))},expected)
