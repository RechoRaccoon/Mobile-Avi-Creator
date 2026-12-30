// GLB (skinned), OBJ with a loose texture and binary FBX (centimetres, rotated node, quads) all end up as the same 1 m plane.
const { OUT } = require('./lib'), fs = require('fs'), { execFileSync } = require('child_process');
module.exports = async t => {
  const dir = `${OUT}/models`; fs.rmSync(dir, { recursive: true, force: true }); fs.mkdirSync(dir, { recursive: true });
  execFileSync('python3', ['-c', `
import struct,json,sys,io,zlib,math
from PIL import Image
d=sys.argv[1]
im=Image.new('RGB',(64,64),(200,180,160)); im.paste((255,0,0),(0,0,16,16)); im.save(d+'/Skin.png'); b=io.BytesIO(); im.save(b,'PNG'); png=b.getvalue()
P=[(-.5,.5,0),(.5,.5,0),(.5,1.5,0),(-.5,1.5,0)]; UV=[(0,0),(1,0),(1,1),(0,1)]
# obj
open(d+'/plane.obj','w').write('o Plane\\n'+''.join('v %f %f %f\\n'%p for p in P)+''.join('vt %f %f\\n'%u for u in UV)+'vn 0 0 1\\nusemtl Skin\\nf 1/1/1 2/2/1 3/3/1 4/4/1\\n')
# glb: the mesh is stored lying one metre lower, a bone lifts it
def pad(x,c=b'\\0'): return x+c*(-len(x)%4)
parts=[struct.pack('<12f',*[c for p in P for c in (p[0],p[1]-1,p[2])]),struct.pack('<12f',*[0,0,1]*4),struct.pack('<8f',*[c for u in UV for c in (u[0],1-u[1])]),struct.pack('<6H',0,1,2,0,2,3),bytes([0,0,0,0]*4),struct.pack('<16f',*[1,0,0,0]*4),struct.pack('<16f',1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1),png]
views=[];bin=b''
for p in parts: views.append(dict(buffer=0,byteOffset=len(bin),byteLength=len(p))); bin+=pad(p)
A=lambda v,c,n,t:dict(bufferView=v,componentType=c,count=n,type=t)
j=dict(asset=dict(version='2.0'),scene=0,scenes=[dict(nodes=[0,1])],nodes=[dict(mesh=0,skin=0,name='Plane'),dict(name='Bone',translation=[0,1,0])],skins=[dict(joints=[1],inverseBindMatrices=6)],
 meshes=[dict(primitives=[dict(attributes=dict(POSITION=0,NORMAL=1,TEXCOORD_0=2,JOINTS_0=4,WEIGHTS_0=5),indices=3,material=0)])],materials=[dict(name='Skin',alphaMode='MASK',alphaCutoff=.3,pbrMetallicRoughness=dict(baseColorTexture=dict(index=0)))],
 textures=[dict(source=0)],images=[dict(bufferView=7,mimeType='image/png',name='Skin')],accessors=[A(0,5126,4,'VEC3'),A(1,5126,4,'VEC3'),A(2,5126,4,'VEC2'),A(3,5123,6,'SCALAR'),A(4,5121,4,'VEC4'),A(5,5126,4,'VEC4'),A(6,5126,1,'MAT4')],bufferViews=views,buffers=[dict(byteLength=len(bin))])
js=pad(json.dumps(j).encode(),b' '); open(d+'/plane.glb','wb').write(b'glTF'+struct.pack('<II',2,28+len(js)+len(bin))+struct.pack('<I',len(js))+b'JSON'+js+struct.pack('<I',len(bin))+b'BIN\\0'+bin)
# fbx 7.4: modelled Z up in centimetres (as Blender writes it), the node turns it upright
class A2:
  def __init__(s,t,v,z=False): s.t=t;s.v=v;s.z=z
def prop(v):
  if isinstance(v,A2):
    raw=struct.pack('<%d%s'%(len(v.v),v.t),*v.v); c=zlib.compress(raw) if v.z else raw; return v.t.encode()+struct.pack('<III',len(v.v),int(v.z),len(c))+c
  if isinstance(v,bytes): return b'R'+struct.pack('<I',len(v))+v
  if isinstance(v,str): e=v.encode(); return b'S'+struct.pack('<I',len(e))+e
  if isinstance(v,float): return b'D'+struct.pack('<d',v)
  if v>=1000: return b'L'+struct.pack('<q',v)
  return b'I'+struct.pack('<i',v)
def node(at,n,ps=(),cs=()):
  pr=b''.join(map(prop,ps)); body=pr; h=13+len(n)
  for c in cs: body+=node(at+h+len(body),*c)
  if cs: body+=b'\\0'*13
  return struct.pack('<IIIB',at+h+len(body),len(ps),len(pr),len(n))+n.encode()+body
V=[(p[0]*100,0.0,p[1]*100) for p in P]
P7=lambda *l:('Properties70',(),[('P',x) for x in l])
top=[('GlobalSettings',(),[P7(('UpAxis','int','Integer','',1),('UnitScaleFactor','double','Number','',1.0))]),
('Objects',(),[('Geometry',(1001,'Plane\\0\\1Geometry','Mesh'),[('Vertices',(A2('d',[c for v in V for c in v],True),)),('PolygonVertexIndex',(A2('i',[0,1,2,-4]),)),
 ('LayerElementNormal',(0,),[('MappingInformationType',('ByPolygonVertex',)),('ReferenceInformationType',('Direct',)),('Normals',(A2('d',[0,-1,0]*4,True),))]),
 ('LayerElementUV',(0,),[('MappingInformationType',('ByPolygonVertex',)),('ReferenceInformationType',('IndexToDirect',)),('UV',(A2('d',[c for u in UV for c in u]),)),('UVIndex',(A2('i',[0,1,2,3]),))]),
 ('LayerElementMaterial',(0,),[('MappingInformationType',('AllSame',)),('ReferenceInformationType',('IndexToDirect',)),('Materials',(A2('i',[0]),))])]),
 ('Model',(1002,'Plane\\0\\1Model','Mesh'),[P7(('Lcl Rotation','Lcl Rotation','','A',-90.0,0.0,0.0))]),('Material',(1003,'Skin\\0\\1Material',''),[]),('Texture',(1004,'Tex\\0\\1Texture',''),[('RelativeFilename',('..\\\\tex\\\\Skin.png',))])]),
('Connections',(),[('C',('OO',1001,1002)),('C',('OO',1002,0)),('C',('OO',1003,1002)),('C',('OP',1004,1003,'DiffuseColor'))])]
out=b'Kaydara FBX Binary  \\0\\x1a\\0'+struct.pack('<I',7400)
for n in top: out+=node(len(out),*n)
open(d+'/plane.fbx','wb').write(out+b'\\0'*200)`, dir]);
  for (const [f, quads] of [['plane.glb', 1], ['plane.obj', 1], ['plane.fbx', 1]]) {
    const files = [f, ...(f.endsWith('glb') ? [] : ['Skin.png'])].map(n => dir + '/' + n);
    const [fc] = await Promise.all([t.p.waitForEvent('filechooser'), t.p.getByText('Import avatar').click()]); await fc.setFiles(files); await t.idle(); await t.sleep(250); await t.shot(f);
    const s = await t.ev(() => { const m = app.S.model, lo = [9, 9, 9], hi = [-9, -9, -9]; for (let i = 0; i < m.pos.length; i++) { lo[i % 3] = Math.min(lo[i % 3], m.pos[i]); hi[i % 3] = Math.max(hi[i % 3], m.pos[i]); } return { lo, hi, tris: m.triMat.length, mats: app.S.p.materials.map(m => m.name), tex: app.S.p.textures.map(t => t.name) }; });
    t.ok(t.near([...s.lo, ...s.hi], [-0.5, 0.5, 0, 0.5, 1.5, 0], 1e-3) && s.tris === 2 && s.mats.join() === 'Skin' && s.tex.join() === 'Skin', f + ' geometry, material and texture', s);
    const c = await t.ev(() => { app.View.updateCam(); return [[-0.45, 1.45, 0], [0.3, 0.7, 0]].map(p => app.View.project(p).slice(0, 2)); }); t.ok(t.near(await t.at(...c[0]), [255, 0, 0]) && t.near(await t.at(...c[1]), [200, 180, 160]), f + ' faces the camera, texture upright', [await t.at(...c[0]), await t.at(...c[1])]);
    await t.ev(() => app.UI.showHome()); await t.sleep(200);
  }
};
