// Layers painted in Avi Creator Essentials: a package as the Unity plugin writes it, against that painter's own arithmetic.
const { OUT } = require('./lib'), fs = require('fs'), { execFileSync } = require('child_process');
const ref = `
import struct,json,sys,zipfile,io,colorsys,math
from PIL import Image
d=sys.argv[1]; N=256; R=range(N)
lum=lambda c:.3*c[0]+.59*c[1]+.11*c[2]
def clipc(c):
  l=lum(c);n=min(c);x=max(c)
  if n<0:c=[l+(v-l)*l/max(l-n,1e-5) for v in c]
  if x>1:c=[l+(v-l)*(1-l)/max(x-l,1e-5) for v in c]
  return c
setl=lambda c,l:clipc([v+l-lum(c) for v in c]); sat=lambda c:max(c)-min(c)
def sets(c,s):
  r=sat(c);return [0,0,0] if r<=1e-5 else [(v-min(c))*s/r for v in c]
hl=lambda b,s:2*b*s if s<.5 else 1-2*(1-b)*(1-s)
def soft(b,s):
  D=((16*b-12)*b+4)*b if b<.25 else math.sqrt(b);return b-(1-2*s)*b*(1-b) if s<.5 else b+(2*s-1)*(D-b)
one={0:lambda b,s:s,1:lambda b,s:b*s,2:lambda b,s:1-(1-b)*(1-s),3:lambda b,s:hl(s,b),4:soft,5:hl,6:min,7:max,8:lambda b,s:0 if b<=0 else min(1,b/max(1-s,1e-5)),9:lambda b,s:1 if b>=1 else 0 if s<=0 else 1-min(1,(1-b)/s),10:lambda b,s:min(1,b+s),11:lambda b,s:max(0,b-s),12:lambda b,s:abs(b-s)}
def blend(b,s,m):
  if m<13:return [one[m](x,y) for x,y in zip(b,s)]
  if m==17:
    t=[b[0]*2-1,b[1]*2-1,b[2]*2];u=[1-2*s[0],1-2*s[1],2*s[2]-1];k=sum(x*y for x,y in zip(t,u))/max(t[2],1e-4);r=[x*k-y for x,y in zip(t,u)];n=math.sqrt(sum(x*x for x in r));return [x/n*.5+.5 for x in r]
  return {13:lambda:setl(sets(s,sat(b)),lum(b)),14:lambda:setl(sets(b,sat(s)),lum(b)),15:lambda:setl(s,lum(b)),16:lambda:setl(b,lum(s))}[m]()
cl=lambda v:min(1,max(0,v))
def adj(c,l):
  h,s,v=colorsys.rgb_to_hsv(*c);q=l['adjust']
  if l['mode']==0:
    t=colorsys.rgb_to_hsv(*l['color'][:3]);r=colorsys.hsv_to_rgb(t[0],t[1],cl(v*t[2]/max(max(q['srcMean'][:3]),.03)))
  elif l['mode']==1:
    r=colorsys.hsv_to_rgb((h+l['hsl'][0]/360)%1,cl(s*(1+l['hsl'][1])),v);z=l['hsl'][2];r=[x+(1-x)*z if z>=0 else x*(1+z) for x in r]
  else: r=[(c[i]-q['srcMean'][i])/max(q['srcStd'][i],.02)*q['refStd'][i]+q['refMean'][i] for i in range(3)]
  return [cl(x) for x in r]
def px(l,x,y):
  if l['kind']=='fill':c=l['color']
  else:
    p=l['_i'][x,y];c=[v/255 for v in p]
  return list(c[:3]),c[3]
def mask(l,x,y): return l['_m'][x,y]/255 if '_m' in l and l['maskOn'] else 1
def comp(L,x,y,flip):
  X=N-1-x if flip else x;d=[0,0,0];a=0
  for i,l in enumerate(L):
    if not l['visible']:continue
    if l['kind']=='adjust':
      if l['clip']:continue
      k=l['opacity']*mask(l,X,y);d=[u+(v-u)*k for u,v in zip(d,adj(d,l))];continue
    c,s=px(l,X,y)
    for m in L[i+1:]:
      if m['kind']!='adjust' or not m['clip']:break
      if m['visible']:
        k=m['opacity']*mask(m,X,y);c=[u+(v-u)*k for u,v in zip(c,adj(c,m))]
    s*=l['opacity']*mask(l,X,y);b=[cl(v) for v in blend(d,c,l['blend'])] if a>0 else c;e=[u+(v-u)*a for u,v in zip(c,b)];o=s+a*(1-s)
    d=[(s*u+a*(1-s)*v)/o for u,v in zip(e,d)] if o>1e-5 else [0,0,0];a=o
  return d,a
`;
const make = `
import random
random.seed(4); files={}
def img(name,f,mode='RGBA'):
  im=Image.new(mode,(N,N));p=im.load()
  for y in R:
    for x in R:p[x,y]=f(x,y)
  b=io.BytesIO();im.save(b,'png');files[name]=b.getvalue();return p
def layer(kind,name,**k):
  l=dict(name=name,kind=kind,file='',mask='',visible=True,maskOn=True,clip=False,flip=False,opacity=1.0,blend=0,mode=0,color=[1,1,1,1],hsl=[0,0,0],adjust=dict(srcMean=[],srcStd=[],refMean=[],refStd=[],srcHist=[],refHist=[],refValid=False));l.update(k);return l
Q=dict(srcMean=[.5,.4,.3,1],srcStd=[.2,.2,.1,0],refMean=[.3,.5,.6,1],refStd=[.1,.3,.2,0],srcHist=[],refHist=[],refValid=True)
base=lambda x,y:(x,y,(x*3+y)//4,255); soft=lambda x,y:((x*7)%256,255-y,(y*5)%256,255 if x>128 else x*2); grad=lambda x,y:y
def paint(t,i,**k):
  f=f'layers/{t}_{i}.png';l=layer('paint','Paint %d'%i,file=f,**k);l['_i']=img(f,soft);return l
def masked(l,t,i):
  l['mask']=f'layers/{t}_{i}_mask.png';l['_m']=img(l['mask'],grad,'L');return l
tex=[]
def add(name,L,**k):
  n=len(tex);f=f'textures/{n}_{name}.png'
  if L[0]['kind']=='base':L[0]['_i']=img(f,base)
  else:img(f,lambda x,y:(0,0,0,0))
  tex.append(dict(file=f,name=name,guid='g%d'%n,path='',role='color',srgb=True,width=N,height=N,layers=L,**k))
B=lambda:layer('base','Base (Body)')
add('Mix',[B(),masked(paint(0,1,blend=1,opacity=.7),0,1),layer('adjust','Hue',mode=1,hsl=[90,-.3,.2],clip=True),masked(layer('adjust','Dark',mode=1,hsl=[-40,.5,-.3],clip=False,opacity=.8),0,3),layer('fill','Red',color=[.9,.2,.1,.6],blend=15,opacity=.5),paint(0,5,visible=False),layer('adjust','Recolor',mode=0,color=[.2,.6,.9,1],adjust=Q,clip=True,opacity=.6)])
add('Clear',[masked(paint(1,0,opacity=.6),1,0),paint(1,1,blend=3,opacity=.5),layer('adjust','Match',mode=2,adjust=Q,clip=False,opacity=.5)])
add('Flip',[layer('base','Base',flip=True),paint(2,1,blend=4,flip=True,opacity=.8)])
for b in range(18): add('Blend%d'%b,[B(),paint(len(tex),1,blend=b,opacity=.8)])
P=[-.5,0,0,.5,0,0,.5,1,0,-.5,1,0];U=[0,0,1,0,1,1,0,1];I=[0,1,2,0,2,3]*len(tex)
mesh=struct.pack('<12f',*P)+struct.pack('<12f',*[0,0,1]*4)+struct.pack('<8f',*U)+struct.pack('<%dI'%len(I),*I)
strip=lambda t:dict(t,layers=[{k:v for k,v in l.items() if k[0]!='_'} for l in t['layers']])
m=dict(app='avi-creator',version=1,name='Painted',avatar=dict(name='Painted'),mesh=dict(file='mesh.bin',vertexCount=4,indexCount=len(I)),objects=[dict(name='Body',path='Body',active=True)],submeshes=[dict(object=0,material=i,start=i*6,count=6) for i in range(len(tex))],textures=[strip(t) for t in tex],
 materials=[dict(name=t['name'],guid='m%d'%i,path='',fileId='1',hidden=i==20,cull=2,mode=0,cutoff=.5,color=[1,1,1,1],emissionColor=[0,0,0,1],shader='Standard',slots=[dict(path='Body',slot=i)],textures=[dict(prop='_MainTex',role='color',tex=i,st=[1,1,0,0])]) for i,t in enumerate(tex)])
with zipfile.ZipFile(d+'/a.zip','w') as z:
  z.writestr('manifest.json',json.dumps(m));z.writestr('mesh.bin',mesh)
  for k,v in files.items():z.writestr(k,v)
exp={}
for t in tex:
  exp[t['name']]=[[x,y,*(lambda r:[*[v*255 for v in r[0]],r[1]*255])(comp(t['layers'],x,y,t['layers'][0]['flip']))] for y in range(5,N,25) for x in range(5,N,19)]
json.dump(exp,open(d+'/exp.json','w'))`;
module.exports = async t => {
  const dir = `${OUT}/essentials`; fs.rmSync(dir, { recursive: true, force: true }); fs.mkdirSync(dir, { recursive: true }); execFileSync('python3', ['-c', ref + make, dir]);
  const [fc] = await Promise.all([t.p.waitForEvent('filechooser'), t.p.getByText('Import avatar').click()]); await fc.setFiles(dir + '/a.zip'); await t.idle(); await t.sleep(300);
  const a = await t.ev(() => app.S.p.textures[0].layers.map(l => [l.type, l.name, l.visible, l.opacity, !!l.mask, !!l.below])); t.ok(JSON.stringify(a.map(l => l[0])) === '["base","paint","adjust","adjust","fill","paint","adjust"]' && a[1][1] === 'Paint 1' && a[1][4] && a[2][5] && !a[3][5] && !a[5][2], 'every layer arrives with its name, mask and settings', a);
  t.ok(await t.ev(() => app.S.model.hidden.reduce((x, y) => x + y, 0)) === 2, 'a material hidden there is hidden here');
  const check = async what => {
    const b64 = await t.ev(async () => { const x = await app.IO.exportZip(), u = new Uint8Array(await x.blob.arrayBuffer()); let s = ''; for (let i = 0; i < u.length; i += 32768) s += String.fromCharCode(...u.subarray(i, i + 32768)); return btoa(s); }); fs.writeFileSync(dir + '/out.zip', Buffer.from(b64, 'base64'));
    const r = JSON.parse(execFileSync('python3', ['-c', `
import zipfile,json,sys,io
from PIL import Image
d=sys.argv[1];z=zipfile.ZipFile(d+'/out.zip');m=json.loads(z.read('manifest.json'));exp=json.load(open(d+'/exp.json'));o={}
for t in m['textures']:
  p=Image.open(io.BytesIO(z.read(t['file']))).convert('RGBA').load();w=0;at=None
  for x,y,*c in exp[t['name']]:
    q=p[x,y];e=max([abs(q[3]-c[3])]+[abs(q[i]-c[i])*min(c[3],q[3])/255 for i in range(3)])
    if e>w:w=e;at=[x,y,q,c]
  o[t['name']]=[round(w,1),t['edited'],at]
print(json.dumps(o))`, dir], { encoding: 'utf8' }));
    // Dodge divides by almost nothing under white paint, so one step of 8-bit rounding shows there.
    const bad = Object.entries(r).filter(([n, v]) => v[0] > (n === 'Blend8' ? 16 : 3.5) || !v[1]); t.ok(Object.keys(r).length === 21 && !bad.length, what, bad);
  };
  await check('all 18 blend modes, masks, adjustments, mirroring and transparency look as in Unity');
  await t.key('layers'); await t.sleep(250); await t.shot('layers'); await t.key('layers');
  const before = await t.ev(() => app.S.p.id); await t.ev(() => app.D.save(true)); await t.p.reload(); await t.sleep(600); await t.ev(async id => { if (app.S.p?.id !== id) await app.D.openProject(id); }, before); await t.idle();
  await check('the same after closing and reopening');
  // the colour matching table: matching an area to itself changes nothing, matching to a brighter one brightens
  const l = await t.ev(() => { const g = m => Array.from({ length: 768 }, (_, i) => Math.exp(-(((i % 256) - m) ** 2) / 800)); const s = app.IO.matchLut(g(120), g(120)), b = app.IO.matchLut(g(100), g(160)); return [s[120] * 255, b[100] * 255]; }); t.ok(Math.abs(l[0] - 120) < 1.5 && Math.abs(l[1] - 160) < 1.5, 'colour matching table', l);
};
