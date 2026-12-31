from pathlib import Path
from http.server import ThreadingHTTPServer,BaseHTTPRequestHandler
import subprocess,tempfile,os,json,threading,urllib.parse
src=Path(__file__).resolve().parents[1]/'arm9/source'
third=Path(__file__).resolve().parents[2]/'third_party/bearssl/inc'
with tempfile.TemporaryDirectory(prefix='pkv-profiles-') as d:
 root=Path(d);roms=root/'roms/nds';roms.mkdir(parents=True)
 for name,tag in [('Pokemon White Version',0),('Volt White',1)]:
  rom=bytearray(512);rom[12:16]=b'IRAE';rom[-1]=tag;(roms/(name+'.nds')).write_bytes(rom)
  (roms/(name+'.sav')).write_bytes((b'L' if not tag else b'V')*524288)
 exe=root/'test'
 subprocess.run([os.environ.get('CC','cc'),'-DPKV_HOST','-Drename=pkv_test_rename',f'-DPKV_TEST_ROOT="{d}"',f'-DPKV_DIR="{d}"',f'-DSP_DIR="{d}"',f'-DPKV_ROMS="{d}/roms"','-I',str(src),'-I',str(third),str(Path(__file__).with_name('pkvault_profiles_test.c')),str(src/'pkvault.c'),str(src/'save_profiles.c'),str(src/'rom_sha256.c'),'-o',str(exe),'-Wall','-Wextra'],check=True)
 class Handler(BaseHTTPRequestHandler):
  uploaded=False
  protocol_version='HTTP/1.1'
  def log_message(self,*a):pass
  def data(self,b,typ='application/json'):
   self.send_response(200);self.send_header('Content-Type',typ);self.send_header('Content-Length',str(len(b)));self.end_headers();self.wfile.write(b)
  def do_GET(self):
   if self.path=='/api/save-infos':
    def rec(name):return dict(id=20,generation=5,version=20,path='./saves-uploads/'+name,trainerName='Artur',tid=44648,lastWriteTime='2026-12-31T12:00:00Z',playTimeInSeconds=3000,duplicates=[])
    r=rec('Pokemon White.sav');r['duplicates']=[rec('White old.sav')]+([rec('Pokemon White Version.sav')] if Handler.uploaded else []);unknown=rec('Pokemon White Version.sav');unknown['id']=99;unknown['version']=0;self.data(json.dumps({'20':r,**({'99':unknown} if not (root/'allow-upload').exists() else {})}).encode())
   else:
    assert self.path=='/api/save-infos/20/download';self.data(b'W'*524288,'application/octet-stream')
  def do_POST(self):
   q=urllib.parse.parse_qs(urllib.parse.urlsplit(self.path).query);assert q['saveFilesNames']==['Pokemon White Version.sav']
   b=self.rfile.read(int(self.headers['Content-Length']));payload=b.split(b'\r\n\r\n',1)[1].split(b'\r\n--OpenDSiPKVault27--')[0];assert payload==b'L'*524288
   Handler.uploaded=True;self.data(b'{}')
 server=ThreadingHTTPServer(('127.0.0.1',0),Handler);threading.Thread(target=server.serve_forever,daemon=True).start()
 try:subprocess.run([str(exe),str(server.server_port)],check=True)
 finally:server.shutdown()
