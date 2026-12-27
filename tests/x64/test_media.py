import hashlib
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('media',ROOT/'scripts/test_x64_media.py')
media=importlib.util.module_from_spec(spec)
spec.loader.exec_module(media)


class MediaTests(unittest.TestCase):
    def test_manifest(self):
        manifest=json.loads(media.MANIFEST.read_text())
        self.assertEqual(media.validate_spec(manifest)['architecture'],'x64')
        bad=manifest|{'url':'https://example.org/'+manifest['filename']}
        with self.assertRaises(ValueError): media.validate_spec(bad)
        with self.assertRaises(ValueError): media.validate_spec(manifest|{'sha256':'invalid'})

    def test_wim_selection(self):
        xml='<WIM><IMAGE INDEX="5"><WINDOWS><ARCH>12</ARCH><EDITIONID>Professional</EDITIONID></WINDOWS></IMAGE><IMAGE INDEX="6"><WINDOWS><ARCH>9</ARCH><EDITIONID>Professional</EDITIONID></WINDOWS></IMAGE></WIM>'
        self.assertEqual(media.select_image(xml.encode('utf-16')),'6')
        with self.assertRaises(ValueError): media.select_image(xml.replace('<ARCH>9</ARCH>','<ARCH>12</ARCH>'))

    def test_integrity(self):
        with tempfile.TemporaryDirectory() as d:
            p=Path(d)/'fixture'; p.write_bytes(b'test')
            good={'size':4,'sha256':hashlib.sha256(b'test').hexdigest()}
            media.verify(p,good)
            with self.assertRaises(ValueError): media.verify(p,good|{'size':9})
            with self.assertRaises(ValueError): media.verify(p,good|{'sha256':'0'*64})

    def test_casefold_extract_paths(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d); (root/'WINDOWS').mkdir()
            sys32=root/'WINDOWS'/'System32'; sys32.mkdir()
            (sys32/'KernelBase.dll').write_bytes(b'fixture')
            self.assertEqual(media.casefold_child(media.casefold_child(root,'windows'),'system32'),sys32)
            self.assertEqual(media.casefold_child(sys32,'kernelbase.dll').name,'KernelBase.dll')
            with self.assertRaises(ValueError): media.casefold_child(sys32,'missing.dll')
            (sys32/'kernelbase.dll').write_bytes(b'duplicate')
            with self.assertRaises(ValueError): media.casefold_child(sys32,'kernelbase.dll')
