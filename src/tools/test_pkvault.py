from http.server import ThreadingHTTPServer, BaseHTTPRequestHandler
from pathlib import Path
import json,threading,subprocess,urllib.parse,tempfile,os
work=tempfile.TemporaryDirectory(prefix='pkvault-test-');root=Path(work.name);(root/'roms/nds').mkdir(parents=True)
source=Path(__file__).resolve().parents[1]/'arm9/source'
exe=root/'test-client'
subprocess.run([os.environ.get('CC','cc'),'-DPKV_HOST',f'-DPKV_TEST_ROOT=\"{root}\"',f'-DPKV_DIR=\"{root}\"',f'-DPKV_ROMS=\"{root}/roms\"','-I',str(source),str(Path(__file__).with_name('pkvault_test_host.c')),str(source/'pkvault.c'),'-I',str(Path(__file__).resolve().parents[2]/'third_party/bearssl/inc'),str(Path(__file__).resolve().parents[1]/'arm9/source/save_profiles.c'),str(Path(__file__).resolve().parents[1]/'arm9/source/rom_sha256.c'),'-o',str(exe),'-Wall','-Wextra'],check=True)
b=bytearray(512);b[12:16]=b'IPKE';(root/'roms/nds/Pokemon HeartGold Version.nds').write_bytes(b)
(root/'roms/nds/Pokemon HeartGold Version.sav').write_bytes(b'\x42'*524288)
cloud=b'\x42'*524288
class Handler(BaseHTTPRequestHandler):
 protocol_version='HTTP/1.1'
 def log_message(self,*args):pass
 def send_data(self,data,ctype='application/json'):
  self.send_response(200);self.send_header('Content-Type',ctype);self.send_header('Transfer-Encoding','chunked');self.end_headers()
  try:
   for n in range(0,len(data),3111):
    part=data[n:n+3111];self.wfile.write(f'{len(part):x}\r\n'.encode()+part+b'\r\n')
   self.wfile.write(b'0\r\n\r\n')
  except (BrokenPipeError,ConnectionResetError):pass
 def do_GET(self):
  with (root/'requests.log').open('a') as f:f.write('GET '+self.path+'\n')
  assert self.path.startswith('/pv/api/')
  mode=(root/'mode').read_text() if (root/'mode').exists() else 'normal'
  if self.path.endswith('/api/save-infos'):
   data={} if mode=='missing' else {'5':{'id':5,'path':'./saves-uploads/Pokemon HeartGold Version.sav','generation':4,'version':7,'duplicates':[],'unused':{'nested':['test',1,True,None]}}}
   if mode=='duplicate':data['6']=dict(data['5'],id=6)
   if mode=='wronggen':data['5']['generation']=5
   self.send_data(json.dumps(data).encode());return
  if mode=='busy':self.send_response(403);self.send_header('Content-Length','0');self.end_headers();return
  if mode=='truncated':
   self.send_response(200);self.send_header('Content-Type','application/octet-stream');self.send_header('Content-Length',str(len(cloud)));self.end_headers();self.wfile.write(cloud[:9000]);self.close_connection=True;return
  if mode=='html':self.send_data(b'<html>wrong route</html>','text/html');return
  self.send_data(cloud if mode!='wrongsize' else b'bad','application/octet-stream')
 def do_POST(self):
  with (root/'requests.log').open('a') as f:f.write('POST '+self.path+'\n')
  global cloud
  path=urllib.parse.urlsplit(self.path);query=urllib.parse.parse_qs(path.query)
  assert path.path=='/pv/api/save-infos' and query['saveFilesNames']==['Pokemon HeartGold Version.sav']
  data=self.rfile.read(int(self.headers['Content-Length']))
  assert self.headers['Content-Type']=='multipart/form-data; boundary=OpenDSiPKVault27'
  head,body=data.split(b'\r\n\r\n',1);assert b'name="saveFiles"' in head
  assert body.endswith(b'\r\n--OpenDSiPKVault27--\r\n');cloud=body[:-len(b'\r\n--OpenDSiPKVault27--\r\n')];assert cloud==b'\x44'*524288
  (root/'mode').write_text('normal');self.send_data(b'{"saveInfos":{},"other":[]}')
server=ThreadingHTTPServer(('127.0.0.1',0),Handler);threading.Thread(target=server.serve_forever,daemon=True).start()
try:subprocess.run([str(exe),str(server.server_port)],check=True)
finally:server.shutdown();work.cleanup()
