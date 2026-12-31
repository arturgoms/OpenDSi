from pathlib import Path
from http.server import ThreadingHTTPServer, BaseHTTPRequestHandler
import tempfile, threading, subprocess, os, json, urllib.parse
source=Path(__file__).resolve().parent
with tempfile.TemporaryDirectory(prefix='pkv-association-') as tmp:
 root=Path(tmp);(root/'roms/nds').mkdir(parents=True)
 rom=bytearray(512);rom[12:16]=b'IRAE';(root/'roms/nds/Pokemon White Version.nds').write_bytes(rom)
 (root/'roms/nds/Pokemon White Version.sav').write_bytes(b'L'*524288)
 exe=root/'test'
 subprocess.run([os.environ.get('CC','cc'),'-DPKV_HOST','-Drename=pkv_test_rename',f'-DPKV_TEST_ROOT="{tmp}"',f'-DPKV_DIR="{tmp}"',f'-DPKV_ROMS="{tmp}/roms"','-I',str(source.parent/'arm9/source'),str(source/'pkvault_association_test.c'),str(source.parent/'arm9/source/pkvault.c'),'-I',str(Path(__file__).resolve().parents[2]/'third_party/bearssl/inc'),str(Path(__file__).resolve().parents[1]/'arm9/source/save_profiles.c'),str(Path(__file__).resolve().parents[1]/'arm9/source/rom_sha256.c'),'-o',str(exe),'-Wall','-Wextra'],check=True)
 class Handler(BaseHTTPRequestHandler):
  protocol_version='HTTP/1.1'
  def log_message(self,*args):pass
  def data(self,b,ctype='application/json',status=200):
   self.send_response(status);self.send_header('Content-Type',ctype);self.send_header('Content-Length',str(len(b)));self.end_headers();self.wfile.write(b)
  def do_GET(self):
   with (root/'requests').open('a') as f:f.write('GET '+self.path+'\n')
   mode=(root/'mode').read_text() if (root/'mode').exists() else 'one'
   if self.path=='/api/save-infos':
    if mode=='badjson':self.data(b'{"broken":');return
    if mode=='offline':self.data(b'failed',status=503);return
    def record(id,version,name,seconds):return dict(id=id,generation=5,version=version,path='./saves-uploads/'+name,trainerName='Artur',tid=44648,lastWriteTime='2026-12-31T12:00:00Z',playTimeInSeconds=seconds,duplicates=[])
    white=record(20,20,'Pokemon White.sav',3000)
    white['duplicates']=[record(20,20,'White old.sav',50)]
    if mode=='changed':white['path']='./saves-uploads/White promoted.sav';white['lastWriteTime']='2026-12-31T13:00:00Z'
    if mode in ('keepactive','postswitch','postunavailable'):
     white['duplicates'].append(record(20,20,'Pokemon White Version.sav',100))
    if mode=='selected-upload':
     white['duplicates'].append(record(20,20,'Pokemon White.sav',3000));white['path']='./saves-uploads/Pokemon White Version.sav'
    records={'20':white,'21':record(21,21,'Pokemon Black.sav',1000),'22':record(22,22,'Pokemon White 2.sav',1000)}
    if mode=='ambiguous':records['30']=record(30,20,'Another White.sav',1200)
    self.data(json.dumps(records).encode());return
   assert self.path in ('/api/save-infos/20/download','/api/save-infos/30/download')
   self.data((b'L' if mode=='selected-upload' else b'W')*524288,'application/octet-stream')
  def do_POST(self):
   with (root/'requests').open('a') as f:f.write('POST '+self.path+'\n')
   q=urllib.parse.parse_qs(urllib.parse.urlsplit(self.path).query)
   assert q['saveFilesNames']==['Pokemon White Version.sav'] # local ROM name wins; remote isn't renamed
   body=self.rfile.read(int(self.headers['Content-Length']))
   payload=body.split(b'\r\n\r\n',1)[1].split(b'\r\n--OpenDSiPKVault27--')[0]
   assert payload==b'L'*524288
   mode=(root/'mode').read_text()
   if mode=='postswitch':(root/'mode').write_text('selected-upload')
   if mode=='postunavailable':(root/'mode').write_text('offline')
   self.data(b'{}')
 server=ThreadingHTTPServer(('127.0.0.1',0),Handler);threading.Thread(target=server.serve_forever,daemon=True).start()
 try:subprocess.run([str(exe),str(server.server_port)],check=True)
 finally:server.shutdown()
