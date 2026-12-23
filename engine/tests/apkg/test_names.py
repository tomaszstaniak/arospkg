# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""A refusal names the entry, the reason and the bytes of an unusual name."""
import json
import os
import tempfile
import unittest
import unittest.mock
from support import *
from test_client import cli
from test_payload import archive, desc

def said(result):return result.stderr+result.stdout

class Diagnostics(unittest.TestCase):
 def inventory(self,build):
  with tempfile.TemporaryDirectory() as d:
   source=Path(d)/'source';source.mkdir();build(source);result=cli('source-inventory',source)
   self.assertNotEqual(result.returncode,0);self.assertNotIn('"files"',result.stdout);return said(result)
 def test_the_source_entry_is_named_with_its_reason(self):
  def nested(name,make):
   def build(s):(s/'Sub').mkdir();(s/'Sub/fine').write_text('x');make(s/'Sub'/name)
   return build
  cases=[(nested('a\\b',lambda p:p.write_text('x')),'Sub/a\\b: a name cannot hold \\ : or "'),
         (nested('bell\x07',lambda p:p.write_text('x')),'Sub/bell\\x07: the name has a control character'),
         (nested('link',lambda p:p.symlink_to('fine')),'Sub/link: links are not supported'),
         (nested('hard',lambda p:os.link(p.parent/'fine',p)),'it is a hard link'),
         (nested('pipe',os.mkfifo),'Sub/pipe: it is neither a file nor a drawer')]
  for build,expected in cases:
   with self.subTest(expected=expected):self.assertIn(expected,self.inventory(build))
 def test_ameta_names_line_and_entry(self):
  def ameta(text):
   def build(s):(s/'Sub').mkdir();(s/'Sub/file').write_text('x');(s/'Sub/.ameta').write_text(text)
   return build
  for text,expected in [('ameta 1\nfile file\ncomment %zz\n','Sub/.ameta, line 3: malformed-escape'),
                        ('ameta 1\nfile z%BF%F3%B3w\ncomment x\n','Sub/.ameta, entry z\\xbf\\xf3\\xb3w'),
                        ('ameta 1\nfile gone\ncomment x\n','entry gone: there is no file or drawer of this name beside it'),
                        ('nothing\n','Sub/.ameta, line ')]:
   with self.subTest(text=text):self.assertIn(expected,self.inventory(ameta(text)))
 def test_the_descriptor_entry_is_named(self):
  entry=json.loads(descriptor())['body']['files'][0]
  def files(*names):return [dict(entry,path=n) for n in names]
  with tempfile.TemporaryDirectory() as d:
   key=Path(d)/'key';self.assertEqual(cli('keygen',key).returncode,0);path=Path(d)/'descriptor.json'
   for listed,expected in [(files('a','b:c'),'b:c: a name cannot hold'),
                           (files('Read','read'),'Read and read: the names differ only in upper and lower case'),
                           (files('b','a'),'a: the file list is not in byte order'),
                           (files('sub/a'),'sub/a: the drawer it lies in is not listed'),
                           (files('a','a/b'),'a/b: the drawer it lies in is listed as a file'),
                           (files('../x'),'"." and ".." are not names')]:
    with self.subTest(expected=expected):
     path.write_bytes(descriptor(files=listed));result=cli('sign-object',key,'descriptor',path)
     self.assertEqual(result.returncode,2);self.assertIn(expected,said(result))
     data=path.read_bytes();pkg=archive(Path(d)/'p.pkg',data);root=Path(d)/'root'
     if not root.exists():lib.apkg_close(init(root))
     refused=cli('install',root,pkg);self.assertEqual(refused.returncode,2);self.assertIn(expected,said(refused));self.assertFalse((root/'demo').exists());pkg.unlink()

class Volumes(unittest.TestCase):
 def test_case_follows_aros(self):
  lib.ak_fold.argtypes=[C.c_int];lib.ak_fold_compare.argtypes=[C.c_char_p,C.c_char_p]
  for a,b,same in [('FRANÇAIS','français',True),('Ñu','ñu',True),('Ø','ø',True),('×','÷',False),('ß','ÿ',False),('A','a',True),('a','b',False)]:
   with self.subTest(a=a):self.assertEqual(lib.ak_fold_compare(a.encode('latin-1'),b.encode('latin-1'))==0,same)
  # As UTF-8 the two are different names on an AROS volume.
  self.assertNotEqual(lib.ak_fold_compare('Ç'.encode(),'ç'.encode()),0)
 def test_a_name_fat_would_change_is_refused_before_the_plan(self):
  import test_client as clients
  entry=json.loads(descriptor())['body']['files'][0]
  with tempfile.TemporaryDirectory() as d,unittest.mock.patch.dict(os.environ,APKG_TEST_NO_OBJECT_NUMBERS='1'):
   root,_=clients.Clients().setup_root_package(d,'root')
   for name,why in [(' lead','the space at the start'),('end.','space or dot at the end'),('end ','space or dot at the end'),('what?','cannot hold * < > ?')]:
    with self.subTest(name=name):
     before=sorted(Path(d).rglob('*'));pkg=archive(Path(d)/'p.pkg',descriptor(files=[dict(entry,path=name)]))
     result=cli('install',root,pkg);pkg.unlink();self.assertEqual(result.returncode,2,said(result));self.assertIn(name+': a FAT volume',said(result));self.assertIn(why,said(result))
     self.assertEqual(sorted(Path(d).rglob('*')),before)

if __name__=='__main__':unittest.main()
