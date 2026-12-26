# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""A refusal names the entry, the reason and the bytes of an unusual name."""
import json
import os
import re
import subprocess
import sys
import tarfile
import tempfile
import unittest
import unittest.mock
from support import *
from test_client import cli, CLI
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
 def test_a_name_longer_than_the_volume_keeps_is_refused_before_the_plan(self):
  import test_client as clients
  entry=json.loads(descriptor())['body']['files'][0]
  with tempfile.TemporaryDirectory() as d,unittest.mock.patch.dict(os.environ,APKG_TEST_NAME_MAX='100'):
   root,_=clients.Clients().setup_root_package(d,'root');before=sorted(Path(d).rglob('*'))
   pkg=archive(Path(d)/'p.pkg',descriptor(files=[dict(entry,path='n'*101)]));result=cli('install',root,pkg);pkg.unlink()
   self.assertEqual(result.returncode,2,said(result));self.assertIn('n'*101+': the name is longer than the volume keeps',said(result));self.assertEqual(sorted(Path(d).rglob('*')),before)
   pkg=archive(Path(d)/'p.pkg',descriptor(files=[dict(entry,path='n'*100)]));result=cli('install',root,pkg);self.assertEqual(result.returncode,16,said(result))

SAMPLES=ROOT/'tests/fixtures/names/names.tar'
def samples(part):
 """{path bytes: content} of one part of the fixture, read from the tar."""
 prefix=f'names/{part}/'.encode()
 with tarfile.open(SAMPLES,encoding='utf-8',errors='surrogateescape') as tar:
  return {os.fsencode(m.name)[len(prefix):]:tar.extractfile(m).read() for m in tar if os.fsencode(m.name).startswith(prefix)}
def wire_path(name):
 try:return name.decode()
 except UnicodeDecodeError:return dict(encoding='hex',value=name.hex())
def rows(files):
 """Descriptor entries for {path bytes: content} and the drawers above them,
 in byte order, as the engine lists them."""
 drawers={name[:i] for name in files for i in range(len(name)) if name[i:i+1]==b'/'}
 return [dict(mode='493',path=wire_path(n),type='directory') if n in drawers else
         dict(data=files[n].hex(),mode='420',path=wire_path(n),sha256=hashlib.sha256(files[n]).hexdigest(),size=str(len(files[n])),type='file')
         for n in sorted(drawers|set(files))]
def on_disk(root):
 base=os.fsencode(root);out={}
 for where,_,names in os.walk(base):
  for n in names:
   path=os.path.join(where,n);out[path[len(base)+1:]]=Path(os.fsdecode(path)).read_bytes()
 return out
def versioned(files,version):
 value=json.loads(descriptor(files=files));value['body']['version']=version;return json.dumps(value,ensure_ascii=False,sort_keys=True,separators=(',',':')).encode()

class Lifecycle(unittest.TestCase):
 def commit(self,*args):
  preview=cli(*args);self.assertEqual(preview.returncode,16,said(preview));done=cli(*args,'--confirm',re.search('Approved plan: ([a-f0-9]{64})',preview.stdout).group(1))
  self.assertEqual(done.returncode,0,said(done));return done
 def test_utf8_names_install_verify_update_repair_roll_back_and_go(self):
  import test_client as clients
  files=samples('utf-8');self.assertIn('Catalogs/français/names.catalog'.encode(),files)
  with tempfile.TemporaryDirectory() as d:
   root,_=clients.Clients().setup_root_package(d,'root');demo=root/'demo'
   one=archive(Path(d)/'1.pkg',versioned(rows(files),'1.0'));newer=dict(files);newer['Żółw'.encode()]=b'second\n';del newer['català.guide'.encode()];newer['Žlutý kůň.guide'.encode()]=b'new\n'
   two=archive(Path(d)/'2.pkg',versioned(rows(newer),'2.0'));mine='Własne żółwie'.encode()
   preview=cli('install',root,one);self.assertIn('Create demo/Catalogs/français/names.catalog',preview.stdout);self.assertFalse(demo.exists())
   self.commit('install',root,one);self.assertEqual(on_disk(demo),files)
   checked=cli('verify',root,'demo');self.assertEqual(checked.returncode,0,said(checked));self.assertIn('ok Żółw.info',checked.stdout)
   (demo/'Español.guide').write_text('mine');(demo/'Własne żółwie').write_text('personal')
   checked=cli('verify',root,'demo');self.assertIn('changed Español.guide',checked.stdout);self.assertIn('unknown Własne żółwie',checked.stdout)
   self.commit('repair',root,'demo');self.assertEqual(on_disk(demo),{**files,mine:b'personal'})
   self.commit('upgrade',root,two);self.assertEqual(on_disk(demo),{**newer,mine:b'personal'})
   self.commit('rollback-last',root,'demo');self.assertEqual(on_disk(demo),{**files,mine:b'personal'})
   self.commit('remove',root,'demo');self.assertEqual(on_disk(demo),{mine:b'personal'})
 def test_an_install_cut_off_anywhere_is_whole_or_absent_after_recovery(self):
  parts=('utf-8',) if sys.platform=='darwin' else ('utf-8','latin-1','latin-2')
  for part,point in ((part,point) for part in parts for point in range(1,8)):
   files=samples(part)
   with self.subTest(part=part,point=point),tempfile.TemporaryDirectory() as d:
    root=Path(d)/'root';c=init(root);p,a=prepared_install(c,files=rows(files));pid=os.fork()
    if pid==0:lib.apkg_test_fault(point,2);execute(c,p,a);os._exit(98)
    os.waitpid(pid,0);self.assertEqual(recover(c)[0],0);there=on_disk(root/'demo') if (root/'demo').exists() else {};self.assertIn(there,({},files));lib.apkg_close(c)
 def test_names_that_are_one_name_on_aros_are_refused(self):
  with tempfile.TemporaryDirectory() as d:
   key=Path(d)/'key';cli('keygen',key);path=Path(d)/'descriptor.json'
   for names,refused in [(['Żółw','żółw'],False),(['Année','ANNée'],True),(['a\u0085b'],True),(['x\u009bm'],True),(['e\u0301','é'],False)]:
    with self.subTest(names=names):
     path.write_bytes(descriptor(files=rows({n.encode():b'x' for n in names})));self.assertEqual(cli('sign-object',key,'descriptor',path).returncode,2 if refused else 0)

class RawBytes(unittest.TestCase):
 def test_non_utf8_names_are_signed_listed_and_kept_as_bytes(self):
  for part,encoding in (('latin-1','latin-1'),('latin-2','iso8859-2')):
   files=samples(part);listed=rows(files);self.assertTrue(any(isinstance(r['path'],dict) for r in listed))
   with self.subTest(part=part),tempfile.TemporaryDirectory() as d:
    key=Path(d)/'key';cli('keygen',key);path=Path(d)/'descriptor.json';path.write_bytes(descriptor(files=listed))
    signed=cli('sign-object',key,'descriptor',path);self.assertEqual(signed.returncode,0,said(signed));(Path(d)/'s').write_text(signed.stdout.rstrip('\n'))
    self.assertEqual(cli('verify-object','descriptor',path,Path(d)/'s').returncode,0)
 def test_one_path_has_one_form(self):
  with tempfile.TemporaryDirectory() as d:
   key=Path(d)/'key';cli('keygen',key);path=Path(d)/'descriptor.json';entry=rows({b'x':b'x'})[0]
   def hexed(b,**more):return dict(encoding='hex',value=b.hex(),**more)
   for value,ok in [(hexed('é'.encode('latin-1')),True),(hexed('é'.encode()),False),(hexed(b'plain'),False),(hexed(b'\xe9\x9b'),False),(hexed(b'\xe9:x'),False),(hexed(b'../\xe9'),False),
                    (hexed(b'\xe9',note='x'),False),(dict(encoding='latin-1',value='e9'),False),(dict(encoding='hex',value='E9'),False),(dict(encoding='hex',value='e'),False),(dict(encoding='hex',value='e900'),False),(dict(encoding='hex',value=''),False),(dict(value='e9'),False)]:
    with self.subTest(value=value):
     path.write_bytes(descriptor(files=[dict(entry,path=value)]));self.assertEqual(cli('sign-object',key,'descriptor',path).returncode,0 if ok else 2)
   both=rows({'É'.encode('latin-1'):b'x','é'.encode('latin-1'):b'x'});path.write_bytes(descriptor(files=both));refused=cli('sign-object',key,'descriptor',path)
   self.assertEqual(refused.returncode,2);self.assertIn('\\xc9 and \\xe9: the names differ only in upper and lower case',said(refused))
   apart=rows({'é'.encode('latin-1'):b'x','é'.encode():b'x'});path.write_bytes(descriptor(files=apart));self.assertEqual(cli('sign-object',key,'descriptor',path).returncode,0)
 @unittest.skipUnless(sys.platform=='darwin','only a volume that refuses such names')
 def test_a_host_that_cannot_hold_the_bytes_refuses_before_the_plan(self):
  import test_client as clients
  with tempfile.TemporaryDirectory() as d:
   root,_=clients.Clients().setup_root_package(d,'root');pkg=archive(Path(d)/'p.pkg',descriptor(files=rows(samples('latin-1'))));before=sorted(Path(d).rglob('*'))
   result=cli('install',root,pkg);self.assertEqual(result.returncode,2,said(result));self.assertIn('Catalogs/Espa\\xf1ol: macOS keeps names in UTF-8 only',said(result));self.assertEqual(sorted(Path(d).rglob('*')),before)
 @unittest.skipIf(sys.platform=='darwin','needs a volume that keeps any bytes')
 def test_the_whole_life_of_a_package_with_raw_names(self):
  import test_client as clients
  for part in ('latin-1','latin-2'):
   files=samples(part)
   with self.subTest(part=part),tempfile.TemporaryDirectory() as d:
    root,_=clients.Clients().setup_root_package(d,'root');demo=root/'demo';commit=Lifecycle.commit;newer={**files,b'n\xf6w':b'x'}
    commit(self,'install',root,archive(Path(d)/'1.pkg',versioned(rows(files),'1.0')));self.assertEqual(on_disk(demo),files)
    Path(os.fsdecode(os.fsencode(demo)+b'/m\xefne')).write_bytes(b'personal');victim=[n for n in sorted(files) if not n.endswith(b'.info')][-1];Path(os.fsdecode(os.fsencode(demo)+b'/'+victim)).write_bytes(b'damage')
    self.assertIn('unknown m\\xefne',cli('verify',root,'demo').stdout);commit(self,'repair',root,'demo');self.assertEqual(on_disk(demo),{**files,b'm\xefne':b'personal'})
    commit(self,'upgrade',root,archive(Path(d)/'2.pkg',versioned(rows(newer),'2.0')));self.assertEqual(on_disk(demo),{**newer,b'm\xefne':b'personal'})
    commit(self,'rollback-last',root,'demo');commit(self,'remove',root,'demo');self.assertEqual(on_disk(demo),{b'm\xefne':b'personal'})

class AuthorTools(unittest.TestCase):
 def drawer(self,d,files,config=()):
  source=Path(d)/'Demo';source.mkdir()
  for name,data in files.items():
   path=Path(os.fsdecode(os.fsencode(source)+b'/'+name));path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(data)
  source.with_name('Demo.arospkg.toml').write_text('id = "demo"\nversion = "1.0"\nsummary = "Names"\ncategory = "util"\nlicense = "MIT"\nkind = "data"\narch = "x86_64"\nabi = "v11"\nsubdir = "Demo"\ndepends = []\ndepends_checked = true\nconfig = ['+', '.join(config)+']\n')
  return source
 def packed(self,d,files,config=()):
  from test_author import build,key_fixture,members
  source=self.drawer(d,files,config);out=Path(d)/'demo.pkg';key=key_fixture(Path(d)/'key');result=build(source,out,key)
  return result,out,key,(json.loads(members(out)['descriptor.json'])['body']['files'] if not result.returncode else None)
 def test_author_drawer_and_channel_with_utf8_names(self):
  files=samples('utf-8')
  with tempfile.TemporaryDirectory() as d:
   catalog=sorted(n for n in files if n.endswith(b'.catalog'))[0]
   result,out,key,listed=self.packed(d,{**files,b'.ameta':b'ameta 1\nfile '+b''.join(b'%%%02X'%c for c in b'\xc5\xbb\xc3\xb3\xc5\x82w.guide')+b'\ncomment x\n'} if b'\xc5\xbb\xc3\xb3\xc5\x82w.guide' in files else files,['"'+catalog.decode()+'"'])
   self.assertEqual(result.returncode,0,result.stderr);self.assertIn('needs apkg 1.1 or later',result.stderr)
   self.assertEqual([r['path'] for r in listed if r.get('config')],['Demo/'+catalog.decode()]);self.assertLessEqual({'Demo/'+n.decode() for n in files},{r['path'] for r in listed})
   channel=[sys.executable,str(ROOT/'tools/apkg-channel'),str(out),'--directory',str(Path(d)/'channel'),'--id','ab'*16,'--sign',str(key),'--engine',str(CLI)]
   refused=subprocess.run(channel,capture_output=True,text=True);self.assertEqual(refused.returncode,1);self.assertIn('names are not plain ASCII',refused.stderr);self.assertFalse((Path(d)/'channel').exists())
   given=subprocess.run(channel+['--file-names'],capture_output=True,text=True);self.assertEqual(given.returncode,0,given.stderr)
 def test_config_takes_the_byte_form_only_for_bytes(self):
  for entry in ('{ encoding = "hex", value = "61" }','{ encoding = "hex", value = "E9" }','{ value = "e9" }','3'):
   with self.subTest(entry=entry),tempfile.TemporaryDirectory() as d:
    result,out,_,_=self.packed(d,{b'a':b'x'},[entry]);self.assertEqual(result.returncode,1);self.assertIn('config must be a list',result.stderr);self.assertFalse(out.exists())
 @unittest.skipIf(sys.platform=='darwin','needs a volume that keeps any bytes')
 def test_author_drawer_with_raw_names(self):
  files=samples('latin-1');catalog=sorted(n for n in files if n.endswith(b'.catalog'))[0]
  with tempfile.TemporaryDirectory() as d:
   result,_,_,listed=self.packed(d,files,['{ encoding = "hex", value = "'+catalog.hex()+'" }']);self.assertEqual(result.returncode,0,result.stderr)
   self.assertEqual([r['path'] for r in listed if r.get('config')],[wire_path(b'Demo/'+catalog)]);self.assertLessEqual({(b'Demo/'+n).hex() for n in files if not n.isascii()},{r['path']['value'] for r in listed if isinstance(r['path'],dict)})

if __name__=='__main__':unittest.main()
