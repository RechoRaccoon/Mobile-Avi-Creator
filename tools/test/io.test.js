// A package exactly as the Unity plugin writes it, through import, painting and export.
const { line, OUT } = require('./lib'), fs = require('fs'), { execFileSync } = require('child_process');
module.exports = async t => {
  const dir = `${OUT}/io`; fs.rmSync(dir, { recursive: true, force: true }); fs.mkdirSync(dir + '/textures', { recursive: true });
  execFileSync('python3', ['-c', `
import struct,json,sys,zipfile
from PIL import Image
d=sys.argv[1]
im=Image.new('RGBA',(1024,512),(200,180,160,255)); px=im.load()
for y in range(512):
  for x in range(1024):
    if y<40 and x<80: px[x,y]=(255,0,0,255)       # top left marker
    if y>470: px[x,y]=(10,200,30,0)               # colour hidden under alpha 0
im.save(d+'/textures/0_Body.png'); Image.new('RGB',(256,256),(0,0,0)).save(d+'/textures/1_Em.png'); Image.new('RGB',(64,64),(5,6,7)).save(d+'/textures/2_Mat.png')
# a front-facing plane with 8x8 quads, UV v up, second submesh behind it
P=[];N=[];U=[];I=[]
def grid(z,sub,ox):
  b=len(P)//3
  for j in range(9):
    for i in range(9): P.extend([-.5+i/8+ox,j/8+.5,z]); N.extend([0,0,1]); U.extend([i/8,j/8])
  s=len(I)
  for j in range(8):
    for i in range(8):
      a=b+j*9+i; I.extend([a,a+1,a+10,a,a+10,a+9])
  return s,len(I)-s
s=[grid(0,0,0),grid(-.3,1,.2)]
open(d+'/mesh.bin','wb').write(struct.pack('<%df'%len(P),*P)+struct.pack('<%df'%len(N),*N)+struct.pack('<%df'%len(U),*U)+struct.pack('<%dI'%len(I),*I))
m=dict(app='avi-creator',version=1,name='Test Avatar',avatar=dict(name='Test Avatar'),mesh=dict(file='mesh.bin',vertexCount=len(P)//3,indexCount=len(I)),objects=[dict(name='Body',path='Body',active=True),dict(name='Off',path='Off',active=False)],
 submeshes=[dict(object=0,material=0,start=s[0][0],count=s[0][1]),dict(object=1,material=1,start=s[1][0],count=s[1][1])],
 textures=[dict(file='textures/0_Body.png',name='Body',guid='aaa',path='Assets/Body.png',role='color',srgb=True),dict(file='textures/1_Em.png',name='Em',guid='bbb',path='Assets/Em.png',role='emission',srgb=True),dict(file='textures/2_Mat.png',name='Mat',guid='ccc',path='Assets/Mat.png',role='data',srgb=True)],
 materials=[dict(name='Skin',guid='m1',path='Assets/Skin.mat',fileId='2100000',cull=2,mode=0,cutoff=.5,color=[1,1,1,1],emissionColor=[1,1,1,1],shader='.poiyomi/Poiyomi Toon',slots=[dict(path='Body',slot=0)],textures=[dict(prop='_MainTex',role='color',tex=0,st=[1,1,0,0]),dict(prop='_EmissionMap',role='emission',tex=1,st=[1,1,0,0]),dict(prop='_Matcap',role='data',tex=2,st=[1,1,0,0])]),dict(name='Cloth',guid='m2',path='Assets/Cloth.mat',fileId='2100000',cull=0,mode=0,color=[.5,.5,.5,1],slots=[dict(path='Off',slot=0)],textures=[])])
open(d+'/manifest.json','w').write(json.dumps(m))
z=zipfile.ZipFile(d+'/a.zip','w',zipfile.ZIP_DEFLATED)
for f in ['manifest.json','mesh.bin','textures/0_Body.png','textures/1_Em.png','textures/2_Mat.png']: z.write(d+'/'+f,f)
z.close()`, dir]);
  const [fc] = await Promise.all([t.p.waitForEvent('filechooser'), t.p.getByText('Import avatar').click()]); await fc.setFiles(dir + '/a.zip'); await t.idle(); await t.sleep(300); await t.shot('imported');
  const s = await t.ev(() => ({ n: app.S.p.name, m: app.S.p.materials.map(m => m.name), t: app.S.p.textures.map(x => [x.name, x.role, x.w, x.h]), hidden: app.S.model.hidden.reduce((a, b) => a + b, 0), quads: new Set(app.S.model.poly).size })); t.ok(s.n === 'Test Avatar' && s.t[0][2] === 1024 && s.t[0][3] === 512 && s.hidden === 128 && s.quads === 128, 'package imports; inactive objects start hidden', s);
  // the image is the right way up: its top left corner is the model's top left corner
  const c = await t.ev(() => { app.View.updateCam(); return [[-0.49, 1.49, 0], [0.4, 1.49, 0], [-0.49, 0.6, 0]].map(p => app.View.project(p).slice(0, 2)); }); t.ok(t.near(await t.at(...c[0]), [255, 0, 0]) && t.near(await t.at(...c[1]), [200, 180, 160]), 'texture orientation', [await t.at(...c[0]), await t.at(...c[1])]);
  await t.ev(() => { app.K.T.color = [0, 0, 1]; app.K.T.brush.size = 0.03; }); const m = await t.ev(() => app.View.project([0, 1, 0])); await t.drag(line([m[0] - 60, m[1]], [m[0] + 60, m[1]])); await t.ev(() => { app.D.addLayer('paint', { glow: true }); app.K.T.color = [0, 1, 0]; }); await t.drag(line([m[0] - 40, m[1] - 60], [m[0] + 40, m[1] - 60]));
  await t.key('textures'); await t.sleep(200); await t.shot('textures'); await t.key('textures'); await t.key('shader'); await t.sleep(200); await t.shot('shader'); await t.key('shader');
  const b64 = await t.ev(async () => { const x = await app.IO.exportZip(), u = new Uint8Array(await x.blob.arrayBuffer()); let s = ''; for (let i = 0; i < u.length; i += 32768) s += String.fromCharCode(...u.subarray(i, i + 32768)); return btoa(s); }); fs.writeFileSync(dir + '/out.zip', Buffer.from(b64, 'base64'));
  const r = JSON.parse(execFileSync('python3', ['-c', `
import zipfile,json,sys,io
from PIL import Image
z=zipfile.ZipFile(sys.argv[1]+'/out.zip'); bad=z.testzip(); m=json.loads(z.read('manifest.json')); src=Image.open(sys.argv[1]+'/textures/0_Body.png').convert('RGBA'); t={x['name']:x for x in m['textures']}
a=Image.open(io.BytesIO(z.read(t['Body']['file']))).convert('RGBA'); e=Image.open(io.BytesIO(z.read(t['Em']['file']))).convert('RGB'); p,q=src.load(),a.load()
same=all(p[x,y]==q[x,y] for y in list(range(0,60,3))+list(range(480,512,3)) for x in range(0,1024,7))
eb=e.load(); W,H=e.size; g=sum(1 for y in range(H) for x in range(W) if eb[x,y][1]>200 and eb[x,y][2]<40); bl=sum(1 for y in range(H) for x in range(W) if eb[x,y][2]>100)
print(json.dumps(dict(bad=bad,size=a.size,same=same,mid=q[512,256],glow=g,blue=bl,edited={k:v['edited'] for k,v in t.items()},matcap=z.read(t['Mat']['file'])==open(sys.argv[1]+'/textures/2_Mat.png','rb').read(),mats=m['materials'][0])))`, dir], { encoding: 'utf8' }));
  t.ok(!r.bad && r.size[0] === 1024 && r.size[1] === 512, 'zip and png are valid, full size', r); t.ok(r.same, 'untouched pixels are bit-exact, also under alpha 0'); t.ok(JSON.stringify(r.mid) === '[0,0,255,255]', 'paint is in the export', r.mid); t.ok(r.glow > 50 && r.blue === 0, 'only the glow layer reaches emission', [r.glow, r.blue]); t.ok(r.matcap && r.edited.Mat === false && r.edited.Body && r.edited.Em, 'untouched textures are copied as they are'); t.ok(r.mats.guid === 'm1' && r.mats.textures.length === 3 && r.mats.slots[0].path === 'Body', 'manifest leads back to the material', r.mats);
};
