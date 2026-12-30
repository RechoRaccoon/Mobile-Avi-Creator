// The paint engine. Every layer is a GPU texture. Strokes are drawn by rasterising the model into UV space and measuring
// each texel's 3D distance to the brush, so paint has no seams and no stretching. Undo and saving work on 256px tiles.
import { blank, gl, HALF, program, texture, target, free, levelsFor } from './gl.js';
import { clamp, dot, sub, cross, norm } from './math.js';

export const TILE = 128, STILE = 256, MAXD = 8;
export const BLENDS = ['Normal', 'Multiply', 'Screen', 'Overlay', 'Add', 'Subtract', 'Darken', 'Lighten', 'Dodge', 'Burn', 'Soft light', 'Hard light', 'Difference', 'Exclusion', 'Divide', 'Hue', 'Saturation', 'Color', 'Value', 'Hue L', 'Saturation L', 'Color L', 'Luminosity', 'Normal detail'];
const PAD = 10;

const VS_TILE = `layout(location=0) in vec2 aT;uniform vec2 uDim;uniform float uTS;uniform vec2 uLvl;out vec2 vUV;
void main(){vec2 c=vec2(gl_VertexID&1,gl_VertexID>>1);vec2 s=uLvl/uDim;vec2 a=floor(aT*uTS*s),b=ceil((aT+1.)*uTS*s);vec2 p=min(mix(a,b,c),uLvl);vUV=p/uLvl;gl_Position=vec4(vUV*2.-1.,0,1);}`;
const VS_GEO = `layout(location=0) in vec3 aP;layout(location=1) in vec3 aN;layout(location=2) in vec2 aU;layout(location=3) in vec2 aX;out vec3 vP;out vec3 vN;out vec2 vU;out vec2 vX;
void main(){vP=aP;vN=aN;vU=aU;vX=aX;gl_Position=vec4(aU*2.-1.,0,1);}`;

const HSV = `vec3 r2h(vec3 c){float v=max(c.r,max(c.g,c.b)),n=v-min(c.r,min(c.g,c.b));float h=n<1e-6?0.:v==c.r?(c.g-c.b)/n:v==c.g?2.+(c.b-c.r)/n:4.+(c.r-c.g)/n;return vec3(fract(h/6.),v<1e-6?0.:n/v,v);}
vec3 h2r(vec3 c){vec3 p=abs(fract(c.xxx+vec3(1.,2./3.,1./3.))*6.-3.);return c.z*mix(vec3(1),clamp(p-1.,0.,1.),c.y);}
float lum(vec3 c){return dot(c,vec3(.299,.587,.114));}`;
const FS_COMP = `in vec2 vUV;out vec4 o;
uniform sampler2D uDst,uSrc,uMask,uGMask,uClip,uClipMask,uStroke,uStrokeCol,uLut;uniform isampler2D uOff;
uniform int uAK,uStraight,uKind,uBlend,uOut,uSM,uST,uSCT,uLock,uHasMask,uHasG,uHasClip,uHasClipMask,uGlow,uAlphaPaint;
uniform float uOpacity,uSO,uMV,uClipA,uBlurR;uniform vec4 uSolid,uSC,uAdj,uAdj2,uA0,uA1,uA2,uA3;uniform ivec2 uDimI;${HSV}
// Avi Creator Essentials' adjustments: recolour, hue/saturation/lightness, match by table, match by averages
vec3 ace(vec3 c){if(uAK==1){vec3 t=r2h(uA0.rgb);return h2r(vec3(t.xy,clamp(r2h(c).z*t.z/max(r2h(uA1.rgb).z,.03),0.,1.)));}
 if(uAK==2){vec3 h=r2h(c);c=h2r(vec3(fract(h.x+uA0.x+1.),clamp(h.y*(1.+uA0.y),0.,1.),h.z));return uA0.z>=0.?mix(c,vec3(1),uA0.z):c*(1.+uA0.z);}
 if(uAK==3){float y=dot(c,vec3(.299,.587,.114));vec3 q=clamp(vec3(y,(c.b-y)*.564+.5,(c.r-y)*.713+.5),0.,1.)*(255./256.)+.5/256.;q=vec3(texture(uLut,vec2(q.x,.5)).r,texture(uLut,vec2(q.y,.5)).g,texture(uLut,vec2(q.z,.5)).b);float r=q.x+(q.z-.5)/.713,b=q.x+(q.y-.5)/.564;return vec3(r,(q.x-.299*r-.114*b)/.587,b);}
 return (c-uA0.rgb)/max(uA1.rgb,vec3(.02))*uA3.rgb+uA2.rgb;}
vec3 adj(vec3 c){if(uAK>0)c=clamp(ace(c),0.,1.);if(uAdj!=vec4(0)){vec3 h=r2h(c);h.x=fract(h.x+uAdj.x);h.y=clamp(h.y*(1.+uAdj.y),0.,1.);c=h2r(h);c+=uAdj.z;c=(c-.5)*(uAdj.w>0.?1./(1.001-uAdj.w):1.+uAdj.w)+.5;}
 if(uAdj2.x>.5)c=1.-c;if(uAdj2.y>0.)c=mix(c,floor(c*uAdj2.y+.5)/uAdj2.y,1.);if(uAdj2.z>.5)c=vec3(lum(c));return clamp(c,0.,1.);}
vec4 stroke(ivec2 q){vec4 k=uSC;if(uSCT==1)k=texelFetch(uStrokeCol,q,0);return vec4(k.rgb,k.a*uSO*texelFetch(uStroke,q,0).r);}
vec4 px(ivec2 q){vec4 s=uKind==2?vec4(uSolid.rgb,1.)*uSolid.a:texelFetch(uSrc,q,0);
 if(uSM>0&&uST==0){vec4 k=stroke(q);
  if(uSM==1)s=uLock==1?vec4(mix(s.rgb,k.rgb*s.a,k.a),s.a):vec4(k.rgb*k.a,k.a)+s*(1.-k.a);
  else if(uSM==2)s*=1.-k.a;
  else if(uSM==3){vec3 a=vec3(0);float w=0.;for(int y=-3;y<=3;y++)for(int x=-3;x<=3;x++){float g=exp(-float(x*x+y*y)*.18);ivec2 r=clamp(q+ivec2(round(vec2(x,y)*uBlurR)),ivec2(0),uDimI-1);a+=texelFetch(uStrokeCol,r,0).rgb*g;w+=g;}s=vec4(a/w*k.a,k.a)+s*(1.-k.a);}}
 return s;}
float mk(ivec2 q){float m=texelFetch(uMask,q,0).r;if(uSM>0&&uST==1){vec4 k=stroke(q);m=mix(m,uMV,k.a);}return m;}
float sl(float a,float b){return b<.5?a-(1.-2.*b)*a*(1.-a):a+(2.*b-1.)*((a<.25?((16.*a-12.)*a+4.)*a:sqrt(a))-a);}
float lw(vec3 c){return dot(c,vec3(.3,.59,.11));}
vec3 setL(vec3 c,float l){c+=l-lw(c);l=lw(c);float n=min(c.r,min(c.g,c.b)),x=max(c.r,max(c.g,c.b));if(n<0.)c=l+(c-l)*l/max(l-n,1e-5);if(x>1.)c=l+(c-l)*(1.-l)/max(x-l,1e-5);return c;}
float sat(vec3 c){return max(c.r,max(c.g,c.b))-min(c.r,min(c.g,c.b));}vec3 setS(vec3 c,float s){float r=sat(c);return r<=1e-5?vec3(0):(c-min(c.r,min(c.g,c.b)))*s/r;}
vec3 blend(vec3 d,vec3 s){
 if(uBlend==19)return setL(setS(s,sat(d)),lw(d));if(uBlend==20)return setL(setS(d,sat(s)),lw(d));if(uBlend==21)return setL(s,lw(d));if(uBlend==22)return setL(d,lw(s));
 if(uBlend==23){vec3 t=d*2.+vec3(-1,-1,0),u=s*vec3(-2,-2,2)+vec3(1,1,-1);return normalize(t*dot(t,u)/max(t.z,1e-4)-u)*.5+.5;}
 if(uBlend==1)return d*s;if(uBlend==2)return 1.-(1.-d)*(1.-s);if(uBlend==3)return mix(2.*d*s,1.-2.*(1.-d)*(1.-s),step(.5,d));
 if(uBlend==4)return d+s;if(uBlend==5)return d-s;if(uBlend==6)return min(d,s);if(uBlend==7)return max(d,s);
 if(uBlend==8)return min(d/max(1.-s,1e-4),1.);if(uBlend==9)return 1.-min((1.-d)/max(s,1e-4),1.);
 if(uBlend==10)return vec3(sl(d.r,s.r),sl(d.g,s.g),sl(d.b,s.b));if(uBlend==11)return mix(2.*d*s,1.-2.*(1.-d)*(1.-s),step(.5,s));
 if(uBlend==12)return abs(d-s);if(uBlend==13)return d+s-2.*d*s;if(uBlend==14)return min(d/max(s,1e-4),1.);
 vec3 a=r2h(d),b=r2h(s);if(uBlend==15)return h2r(vec3(b.y<1e-4?a.x:b.x,b.y<1e-4?0.:a.y,a.z));if(uBlend==16)return h2r(vec3(a.x,b.y,a.z));if(uBlend==17)return h2r(vec3(b.xy,a.z));if(uBlend==18)return h2r(vec3(a.xy,b.z));return s;}
void main(){ivec2 p=ivec2(gl_FragCoord.xy);
 if(uOut==1){o=px(p);return;}if(uOut==2){o=vec4(mk(p));return;}if(uOut==5){vec4 s=texelFetch(uSrc,p,0);float k=uOpacity*(uHasMask==1?mk(p):1.);vec3 c=uStraight==1?s.rgb:s.a>0.?s.rgb/s.a:vec3(0);c=mix(c,adj(c),k);o=vec4(uStraight==1?c:c*s.a,s.a);return;}if(uKind==9){o=uSolid;return;}
 ivec2 q=clamp(p+texelFetch(uOff,p,0).xy,ivec2(0),uDimI-1);vec4 d=texelFetch(uDst,p,0);if(uOut==4&&d.a>0.)d.rgb/=d.a;
 float a=uOpacity;if(uHasMask==1)a*=mk(q);if(uHasG==1){float m=texelFetch(uGMask,q,0).r;if(uSM>0&&uST==2){vec4 k=stroke(q);m=mix(m,uMV,k.a);}a*=m;}
 if(uHasClip==1)a*=texelFetch(uClip,q,0).a;a*=uClipA;if(uHasClipMask==1)a*=texelFetch(uClipMask,q,0).r;
 vec3 c;float da=d.a;
 if(uKind==0){vec4 s=texelFetch(uSrc,p,0);c=adj(s.rgb);da=mix(d.a,s.a,a);}
 else if(uKind==3){c=adj(d.rgb);}
 else{vec4 s=px(q);c=adj(s.a>0.?s.rgb/s.a:vec3(0));a*=s.a;if(uAlphaPaint==1){da=da+(1.-da)*a;if(uGlow==0&&uOut==0){vec3 e=mix(c,clamp(blend(d.rgb,c),0.,1.),d.a);o=vec4(da>1e-5?(a*e+d.a*(1.-a)*d.rgb)/da:d.rgb,da);return;}}}
 if(uOut==4){if(uKind==3){o=vec4(mix(d.rgb,c,a)*d.a,d.a);return;}vec3 b=clamp(blend(d.rgb,c),0.,1.);o=vec4(a*(1.-d.a)*c+a*d.a*b+(1.-a)*d.a*d.rgb,a+d.a*(1.-a));return;}
 if(uGlow==1)c=vec3(0);else if(uGlow==0)c=clamp(blend(d.rgb,c),0.,1.);
 o=vec4(mix(d.rgb,c,a),da);}`;
const FS_MIP = `uniform sampler2D uSrc;uniform int uL;out vec4 o;void main(){ivec2 p=ivec2(gl_FragCoord.xy)*2,m=textureSize(uSrc,uL)-1;
o=(texelFetch(uSrc,min(p,m),uL)+texelFetch(uSrc,min(p+ivec2(1,0),m),uL)+texelFetch(uSrc,min(p+ivec2(0,1),m),uL)+texelFetch(uSrc,min(p+1,m),uL))*.25;}`;
const FS_COPY = `in vec2 vUV;uniform sampler2D uSrc;uniform isampler2D uOff;uniform int uUseOff;out vec4 o;void main(){ivec2 s=textureSize(uSrc,0);if(uUseOff==1){ivec2 p=min(ivec2(vUV*vec2(s)),s-1);o=texelFetch(uSrc,clamp(p+texelFetch(uOff,p,0).xy,ivec2(0),s-1),0);}else o=texture(uSrc,vUV);}`;
const FS_COVER = `out ivec4 o;void main(){o=ivec4(0);}`;
const FS_JFA = `uniform isampler2D uSrc;uniform int uStep,uLast;out ivec4 o;void main(){ivec2 p=ivec2(gl_FragCoord.xy),m=textureSize(uSrc,0);ivec2 b=ivec2(127);int bd=99999;
for(int y=-1;y<=1;y++)for(int x=-1;x<=1;x++){ivec2 d=ivec2(x,y)*uStep,n=p+d;if(n.x<0||n.y<0||n.x>=m.x||n.y>=m.y)continue;ivec2 v=texelFetch(uSrc,n,0).xy;if(v.x==127)continue;v+=d;int l=v.x*v.x+v.y*v.y;if(l<bd){bd=l;b=v;}}
if(uLast==1&&(b.x==127||bd>${PAD * PAD}))b=ivec2(0);o=ivec4(b,0,0);}`;
const DEPTHVIS = `uniform mat4 uVP;uniform sampler2D uDepth;uniform vec2 uNF;
float lin(float z){return uNF.x*uNF.y/(uNF.y-z*(uNF.y-uNF.x));}
float vis(vec3 p,float bias){vec4 c=uVP*vec4(p,1);if(c.w<=0.)return 1.;vec3 n=c.xyz/c.w*.5+.5;if(n.x<0.||n.y<0.||n.x>1.||n.y>1.)return 1.;return lin(n.z)<=lin(texture(uDepth,n.xy).r)+bias?1.:0.;}`;
// A = start.xyz + radius, B = end.xyz + radius, N = normal + (1 = test occlusion), T = tangent + flow
const FS_DAB = `in vec3 vP;in vec3 vN;in vec2 vX;out vec4 o;uniform vec4 uA[${MAXD}],uB[${MAXD}],uN[${MAXD}],uT[${MAXD}];uniform int uCount,uTip,uFace;uniform float uHard,uSize,uBias;uniform sampler2D uAlpha;${DEPTHVIS}
void main(){float acc=0.;vec3 dx=dFdx(vP),dy=dFdy(vP);float ts=max(length(dx),length(dy));vec3 n=normalize(vN);
for(int i=0;i<uCount;i++){vec3 a=uA[i].xyz,b=uB[i].xyz,ab=b-a;float t=clamp(dot(vP-a,ab)/max(dot(ab,ab),1e-20),0.,1.);float r=mix(uA[i].w,uB[i].w,t);vec3 e=vP-(a+ab*t);float d=length(e),c;
 if(d>r*1.5+ts)continue;
 if(uTip==0){float w=max(ts,r*(1.-uHard));c=clamp((r-d)/w+.5*ts/w,0.,1.);if(w>ts*1.5)c=c*c*(3.-2.*c);}
 else{vec3 N=uN[i].xyz,T=uT[i].xyz,B=cross(N,T);vec2 l=vec2(dot(e,T),dot(e,B));l*=d/max(length(l),1e-9)/r;/* wrap: distance along the surface, not across a flat plane */if(abs(l.x)>1.||abs(l.y)>1.)continue;c=texture(uAlpha,l*.5+.5).r;}
 if(uFace==1)c*=smoothstep(-.05,.1,dot(n,uN[i].xyz));
 if(c<=0.)continue;
 if(uN[i].w>.5&&vX.x<.5)c*=vis(vP,uBias>0.?uBias:max(r*.3,uSize*.002));
 float f=uT[i].w;if(uTip==0&&f>=1.)acc=max(acc,c);else acc+=c*f*(1.-acc);}
o=vec4(acc);}`;
// Colour that follows the screen: stencil projection, clone and smudge.
const FS_PROJ = `in vec3 vP;out vec4 o;uniform mat4 uVP;uniform mat3 uM;uniform sampler2D uImg;void main(){vec4 c=uVP*vec4(vP,1);vec3 q=uM*vec3(c.xy/c.w*.5+.5,1);vec2 u=q.xy;o=(u.x<0.||u.y<0.||u.x>1.||u.y>1.||c.w<=0.)?vec4(0):texture(uImg,u);}`;
const FS_SMUDGE = `in vec3 vP;in vec3 vN;out vec4 o;uniform mat4 uVP;uniform sampler2D uImg,uSrc;uniform vec2 uShift;uniform vec4 uA0,uN0;uniform float uK,uHard,uSize;uniform sampler2D uDepth;uniform vec2 uNF;
float lin(float z){return uNF.x*uNF.y/(uNF.y-z*(uNF.y-uNF.x));}
void main(){vec4 s=texelFetch(uSrc,ivec2(gl_FragCoord.xy),0);vec4 c=uVP*vec4(vP,1);vec3 n=c.xyz/c.w*.5+.5;float d=length(vP-uA0.xyz)/uA0.w;float m=(1.-smoothstep(min(uHard,.95),1.,d))*uK*step(0.,dot(vN,uN0.xyz));
if(uN0.w>.5&&lin(n.z)>lin(texture(uDepth,n.xy).r)+max(uA0.w*.3,uSize*.002))m=0.;vec2 u=n.xy-uShift;if(u.x<0.||u.y<0.||u.x>1.||u.y>1.)m=0.;o=mix(s,texture(uImg,u),m);}`;
const FS_FILL = `in vec3 vP;out vec4 o;uniform int uMode;uniform vec3 uGA,uGB;uniform vec4 uC0,uC1;uniform vec3 uCam;void main(){if(uMode==0){o=vec4(1);return;}vec3 d=uGB-uGA;float t=uMode==1?dot(vP-uGA,d)/dot(d,d):length(vP-uGA)/length(d);t=clamp(t,0.,1.);vec4 a=mix(uC0*vec4(vec3(uC0.a),1),uC1*vec4(vec3(uC1.a),1),t);o=vec4(a.a>0.?a.rgb/a.a:vec3(0),a.a);}`;
// Generated fills and masks: patterns, gradients, noise, edges, occlusion, light.
const FS_GEN = `in vec3 vP;in vec3 vN;in vec2 vU;in vec2 vX;out vec4 o;uniform int uGen,uProj,uInv,uMaskOut;uniform float uScale,uRot,uLo,uHi,uSeed,uSize;uniform vec3 uLoB,uHiB,uDir;uniform vec4 uC0,uC1;uniform sampler2D uImg;uniform float uAsp;uniform vec2 uOffs;
float h3(vec3 p){p=fract(p*.3183099+.1+uSeed*.017);p*=17.;return fract(p.x*p.y*p.z*(p.x+p.y+p.z));}
float ns(vec3 x){vec3 i=floor(x),f=fract(x);f=f*f*(3.-2.*f);return mix(mix(mix(h3(i),h3(i+vec3(1,0,0)),f.x),mix(h3(i+vec3(0,1,0)),h3(i+vec3(1,1,0)),f.x),f.y),mix(mix(h3(i+vec3(0,0,1)),h3(i+vec3(1,0,1)),f.x),mix(h3(i+vec3(0,1,1)),h3(i+1.),f.x),f.y),f.z);}
float fbm(vec3 p){float a=.5,s=0.;for(int i=0;i<5;i++){s+=a*ns(p);p=p*2.03+7.1;a*=.5;}return s/.97;}
float vor(vec3 p){vec3 i=floor(p),f=fract(p);float a=9.,b=9.;for(int x=-1;x<=1;x++)for(int y=-1;y<=1;y++)for(int z=-1;z<=1;z++){vec3 g=vec3(x,y,z),c=g+vec3(h3(i+g),h3(i+g+31.),h3(i+g+57.))-f;float d=dot(c,c);if(d<a){b=a;a=d;}else if(d<b)b=d;}return sqrt(b)-sqrt(a);}
vec2 rot(vec2 p){float c=cos(uRot),s=sin(uRot);return mat2(c,s,-s,c)*p;}
float pat(vec2 u){vec2 p=rot(u)*uScale+uOffs;vec2 f=fract(p);
 if(uGen==5)return step(.5,f.x);if(uGen==6)return mod(floor(p.x)+floor(p.y),2.);if(uGen==7)return 1.-smoothstep(.28,.3,length(f-.5));
 if(uGen==8)return max(step(.92,f.x),step(.92,f.y));if(uGen==9){vec2 r=vec2(1.,1.732),h=r*.5;vec2 a=mod(p,r)-h,b=mod(p-h,r)-h;vec2 g=dot(a,a)<dot(b,b)?a:b;g=abs(g);return smoothstep(.44,.46,max(dot(g,normalize(r)),g.x));}
 return 0.;}
vec4 img(vec2 u){vec2 p=rot(u)*uScale+uOffs;p.y*=uAsp;return texture(uImg,p);}
void main(){vec3 P=(vP-uLoB)/uSize,n=normalize(vN);vec3 w=pow(abs(n),vec3(6));w/=w.x+w.y+w.z;float t=0.;vec4 c;
 if(uGen==1){vec3 r=(vP-uLoB)/max(uHiB-uLoB,vec3(1e-6));t=dot(r-.5,uDir)+.5;}
 else if(uGen==2)t=fbm(P*uScale*4.);else if(uGen==3)t=smoothstep(0.,.25,vor(P*uScale*4.));
 else if(uGen==10)t=(vX.x-.5)*2.;else if(uGen==11)t=1.-vX.y;else if(uGen==12)t=dot(n,uDir)*.5+.5;else if(uGen==13)t=(.5-vX.x)*2.;
 else if(uGen==14)t=fbm(P*uScale*4.)*.7+(vX.x-.35)*.9;
 else if(uGen==4){c=uProj==0?img(vU):img(P.zy)*w.x+img(P.xz)*w.y+img(P.xy)*w.z;}
 else if(uGen>=5)t=uProj==0?pat(vU):w.x>.5?pat(P.zy):w.y>.5?pat(P.xz):pat(P.xy);
 if(uGen==4){if(uMaskOut==1){t=dot(c.rgb,vec3(.333))*c.a;}else{o=vec4(c.rgb*c.a,c.a);return;}}
 else if(uGen<5||uGen>9)t=smoothstep(min(uLo,uHi-1e-4),max(uHi,uLo+1e-4),t);
 if(uInv==1)t=1.-t;if(uMaskOut==1){o=vec4(t);return;}vec4 a=mix(vec4(uC0.rgb*uC0.a,uC0.a),vec4(uC1.rgb*uC1.a,uC1.a),t);o=a;}`;

let P = {}, tileBuf, tileVAO, geoBuf, geoVAO, accum = null, strokeTex = null, strokeCol = null, whiteTex;
export const E = { px: new Map(), stacks: new Map(), white: null, budget: 0, onPx: null };

export function initEngine() {
  P = { comp: program(VS_TILE, FS_COMP), fetch: program(VS_TILE, `uniform sampler2D uSrc;out vec4 o;void main(){o=texelFetch(uSrc,ivec2(gl_FragCoord.xy),0);}`), mip: program(VS_TILE, FS_MIP), copy: program(VS_TILE, FS_COPY), jfa: program(VS_TILE, FS_JFA), cover: program(VS_GEO, FS_COVER),
    dab: program(VS_GEO, FS_DAB), proj: program(VS_GEO, FS_PROJ), smudge: program(VS_GEO, FS_SMUDGE), fill: program(VS_GEO, FS_FILL), gen: program(VS_GEO, FS_GEN) };
  tileVAO = gl.createVertexArray(); tileBuf = gl.createBuffer(); gl.bindVertexArray(tileVAO); gl.bindBuffer(gl.ARRAY_BUFFER, tileBuf);
  gl.enableVertexAttribArray(0); gl.vertexAttribPointer(0, 2, gl.UNSIGNED_SHORT, false, 0, 0); gl.vertexAttribDivisor(0, 1);
  geoVAO = gl.createVertexArray(); geoBuf = gl.createBuffer(); gl.bindVertexArray(geoVAO); gl.bindBuffer(gl.ARRAY_BUFFER, geoBuf);
  [[0, 3, 0], [1, 3, 12], [2, 2, 24], [3, 2, 32]].forEach(([l, n, o]) => { gl.enableVertexAttribArray(l); gl.vertexAttribPointer(l, n, gl.FLOAT, false, 40, o); });
  gl.bindVertexArray(null);
  whiteTex = E.white = texture(1, 1); gl.bindTexture(gl.TEXTURE_2D, whiteTex); gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, 1, 1, gl.RGBA, gl.UNSIGNED_BYTE, new Uint8Array([255, 255, 255, 255]));
  blank.float = whiteTex; blank.int = GL_NULL_OFF();
  const mem = navigator.deviceMemory || 4; E.budget = (mem >= 8 ? 1400 : mem >= 4 ? 700 : 350) * 1e6;
}

/* ---------- tiles ---------- */
const tw = w => Math.ceil(w / TILE);
export function allTiles(w, h) { const s = new Set(); for (let i = 0, n = tw(w) * tw(h); i < n; i++) s.add(i); return s; }
function quads(prog, tiles, w, h, level = 0) {
  const n = tiles.size, cols = tw(w), full = n >= cols * tw(h), a = new Uint16Array(full ? 2 : n * 2);
  if (!full) { let i = 0; for (const t of tiles) { a[i++] = t % cols; a[i++] = t / cols | 0; } }
  prog.f2('uDim', w, h).f('uTS', full ? Math.max(w, h) : TILE).f2('uLvl', Math.max(1, w >> level), Math.max(1, h >> level));
  gl.bindVertexArray(tileVAO); gl.bindBuffer(gl.ARRAY_BUFFER, tileBuf); gl.bufferData(gl.ARRAY_BUFFER, a, gl.STREAM_DRAW);
  if (n) gl.drawArraysInstanced(gl.TRIANGLE_STRIP, 0, 4, full ? 1 : n);
}
export function markUV(tiles, w, h, u0, v0, u1, v1) {
  const c = tw(w), r = tw(h), x0 = clamp(Math.floor((u0 * w - PAD) / TILE), 0, c - 1), x1 = clamp(Math.floor((u1 * w + PAD) / TILE), 0, c - 1), y0 = clamp(Math.floor((v0 * h - PAD) / TILE), 0, r - 1), y1 = clamp(Math.floor((v1 * h + PAD) / TILE), 0, r - 1);
  if (u1 * w + PAD < 0 || v1 * h + PAD < 0 || u0 * w - PAD > w || v0 * h - PAD > h) return;
  for (let y = y0; y <= y1; y++) for (let x = x0; x <= x1; x++) tiles.add(y * c + x);
}

/** Uploads an image with mipmaps so it can be scaled cleanly. */
export function imageTexture(bmp) {
  const t = texture(bmp.width, bmp.height, gl.RGBA8, { linear: true, levels: levelsFor(bmp.width, bmp.height), wrap: gl.REPEAT }); gl.bindTexture(gl.TEXTURE_2D, t);
  gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, gl.RGBA, gl.UNSIGNED_BYTE, bmp); gl.generateMipmap(gl.TEXTURE_2D); return t;
}

/* ---------- pixel stores ---------- */
export class Px {
  constructor(id, w, h, ch = 4, straight = false) { Object.assign(this, { id, w, h, ch, straight, dirty: new Set() }); this.tex = texture(w, h, ch === 1 ? gl.R8 : gl.RGBA8); E.px.set(id, this); this.clear(0); }
  clear(v = 0) { target(this.tex); gl.clearColor(v, v, v, v); gl.clear(gl.COLOR_BUFFER_BIT); }
  touch(tiles) { // composite tiles -> storage tiles
    const c = tw(this.w), sc = Math.ceil(this.w / STILE), k = STILE / TILE;
    for (const t of tiles) this.dirty.add((((t / c | 0) / k) | 0) * sc + ((t % c) / k | 0));
  }
  touchAll() { for (let i = 0, n = Math.ceil(this.w / STILE) * Math.ceil(this.h / STILE); i < n; i++) this.dirty.add(i); }
  rect(i) { const sc = Math.ceil(this.w / STILE), x = (i % sc) * STILE, y = (i / sc | 0) * STILE; return [x, y, Math.min(STILE, this.w - x), Math.min(STILE, this.h - y)]; }
  /** Copies storage tiles off the GPU without stalling it. The copy is ordered: later drawing does not change it. */
  read(list) {
    list = [...list]; const rects = list.map(i => this.rect(i)), rgba = this.ch === 4, sizes = rects.map(r => r[2] * r[3] * 4), total = sizes.reduce((a, b) => a + b, 0);
    if (!total) return Promise.resolve([]);
    const buf = gl.createBuffer(); target(this.tex); gl.bindBuffer(gl.PIXEL_PACK_BUFFER, buf); gl.bufferData(gl.PIXEL_PACK_BUFFER, total, gl.STREAM_READ);
    let o = 0; rects.forEach((r, i) => { gl.readPixels(r[0], r[1], r[2], r[3], gl.RGBA, gl.UNSIGNED_BYTE, o); o += sizes[i]; });
    gl.bindBuffer(gl.PIXEL_PACK_BUFFER, null); const sync = gl.fenceSync(gl.SYNC_GPU_COMMANDS_COMPLETE, 0); gl.flush();
    return new Promise((ok, no) => {
      const poll = () => {
        if (gl.isContextLost()) return no(new Error('context lost'));
        const s = gl.clientWaitSync(sync, 0, 0); if (s === gl.TIMEOUT_EXPIRED) return setTimeout(poll, 2);
        gl.deleteSync(sync); gl.bindBuffer(gl.PIXEL_PACK_BUFFER, buf); let o = 0;
        const out = rects.map((r, i) => {
          let d = new Uint8Array(sizes[i]); gl.getBufferSubData(gl.PIXEL_PACK_BUFFER, o, d); o += sizes[i];
          if (!rgba) { const g = new Uint8Array(d.length / 4); for (let k = 0; k < g.length; k++) g[k] = d[k * 4]; d = g; }
          return { i: list[i], d };
        });
        gl.bindBuffer(gl.PIXEL_PACK_BUFFER, null); gl.deleteBuffer(buf); ok(out);
      }; poll();
    });
  }
  write(tiles) {
    gl.activeTexture(gl.TEXTURE15); gl.bindTexture(gl.TEXTURE_2D, this.tex);
    for (const { i, d } of tiles) { const r = this.rect(i); gl.texSubImage2D(gl.TEXTURE_2D, 0, r[0], r[1], r[2], r[3], this.ch === 1 ? gl.RED : gl.RGBA, gl.UNSIGNED_BYTE, d); this.dirty.add(i); }
  }
  tilesOf(list) { const s = new Set(), c = tw(this.w), r = tw(this.h), sc = Math.ceil(this.w / STILE), k = STILE / TILE; for (const i of list) for (let y = 0; y < k; y++) for (let x = 0; x < k; x++) { const X = (i % sc) * k + x, Y = (i / sc | 0) * k + y; if (X < c && Y < r) s.add(Y * c + X); } return s; }
  /** An ImageBitmap (already flipped, not premultiplied); layers store premultiplied pixels, base images stay exact. */
  fromImage(bmp) {
    const t = imageTexture(bmp);
    target(this.tex); gl.disable(gl.BLEND); P.copy.use().tex('uSrc', t).tex('uOff', null).i('uUseOff', 0); quads(P.copy, allTiles(this.w, this.h), this.w, this.h); free(t); this.touchAll();
  }
  free() { free(this.tex); E.px.delete(this.id); }
  get bytes() { return this.w * this.h * this.ch; }
}

function ensureShared(w, h) {
  if (!accum || accum[0].w !== w || accum[0].h !== h) { accum?.forEach(free); accum = [texture(w, h), texture(w, h)]; }
}
function ensureStroke(w, h) {
  if (!strokeTex || strokeTex.w !== w || strokeTex.h !== h) { free(strokeTex); free(strokeCol); strokeCol = null; strokeTex = texture(w, h, HALF ? gl.R16F : gl.R8); clearTex(strokeTex); }
}
const clearTex = t => { target(t); gl.clearColor(0, 0, 0, 0); gl.clear(gl.COLOR_BUFFER_BIT); };

/* ---------- geometry in UV space ---------- */
/** Interleaved pos, normal, uv, (curvature, ao). flat: positions are the UVs themselves, for painting in the 2D view. */
export function geometry(ctx, tris, flat = false, near = null) {
  const { model: m, st } = ctx, { idx, pos, nrm, uv, triMat, curv, ao } = m, out = []; let buf = new Float32Array(Math.max(1, tris.length) * 30), n = 0;
  const asp = ctx.w / ctx.h, U = [0, 0, 0], V = [0, 0, 0];
  for (const t of tris) {
    const s = st[triMat[t]]; if (!s) continue;
    for (let k = 0; k < 3; k++) { const v = idx[t * 3 + k]; U[k] = uv[v * 2] * s[0] + s[2]; V[k] = uv[v * 2 + 1] * s[1] + s[3]; }
    const u0 = Math.min(...U), u1 = Math.max(...U), v0 = Math.min(...V), v1 = Math.max(...V), e = 1e-4;
    const a0 = Math.floor(u0 + e), a1 = Math.min(Math.max(a0, Math.ceil(u1 - e) - 1), a0 + 3), b0 = Math.floor(v0 + e), b1 = Math.min(Math.max(b0, Math.ceil(v1 - e) - 1), b0 + 3);
    for (let b = b0; b <= b1; b++) for (let a = a0; a <= a1; a++) {
      if (n + 30 > buf.length) { const g = new Float32Array(buf.length * 2); g.set(buf); buf = g; }
      for (let k = 0; k < 3; k++) {
        const v = idx[t * 3 + k], x = U[k] - a, y = V[k] - b;
        if (flat) { buf[n] = x * asp; buf[n + 1] = y; buf[n + 2] = 0; buf[n + 3] = 0; buf[n + 4] = 0; buf[n + 5] = 1; }
        else { buf[n] = pos[v * 3]; buf[n + 1] = pos[v * 3 + 1]; buf[n + 2] = pos[v * 3 + 2]; buf[n + 3] = nrm[v * 3]; buf[n + 4] = nrm[v * 3 + 1]; buf[n + 5] = nrm[v * 3 + 2]; }
        buf[n + 6] = x; buf[n + 7] = y; buf[n + 8] = near ? near.has(t) ? 1 : 0 : curv ? curv[v] : 0.5; buf[n + 9] = ao ? ao[v] : 1; n += 10;
      }
    }
  }
  return buf.subarray(0, n);
}
function drawGeo(data) { if (!data.length) return; gl.bindVertexArray(geoVAO); gl.bindBuffer(gl.ARRAY_BUFFER, geoBuf); gl.bufferData(gl.ARRAY_BUFFER, data, gl.STREAM_DRAW); gl.drawArrays(gl.TRIANGLES, 0, data.length / 10); }
function geoTiles(tiles, w, h, d) { for (let i = 0; i < d.length; i += 30) markUV(tiles, w, h, Math.min(d[i + 6], d[i + 16], d[i + 26]), Math.min(d[i + 7], d[i + 17], d[i + 27]), Math.max(d[i + 6], d[i + 16], d[i + 26]), Math.max(d[i + 7], d[i + 17], d[i + 27])); }

/** Which texels just outside a UV island should copy which texel inside it, so seams never show. */
export function makeOffsets(ctx) {
  const { w, h } = ctx; let a = texture(w, h, gl.RG8I), b = texture(w, h, gl.RG8I);
  gl.disable(gl.BLEND); target(a); gl.clearBufferiv(gl.COLOR, 0, [127, 127, 0, 0]); P.cover.use(); drawGeo(geometry(ctx, ctx.tris()));
  const all = allTiles(w, h);
  [8, 4, 2, 1].forEach((s, i) => { target(b); P.jfa.use().tex('uSrc', a).i('uStep', s).i('uLast', i === 3 ? 1 : 0); quads(P.jfa, all, w, h); [a, b] = [b, a]; });
  free(b); return a;
}

/* ---------- compositing ---------- */
const GL_NULL_OFF = () => E.zeroOff ||= (() => { const t = texture(1, 1, gl.RG8I); target(t); gl.clearBufferiv(gl.COLOR, 0, [0, 0, 0, 0]); return t; })();
export function newStack(ctx) { const L = levelsFor(ctx.w, ctx.h); return { w: ctx.w, h: ctx.h, comp: texture(ctx.w, ctx.h, gl.RGBA8, { levels: L, linear: true, wrap: gl.REPEAT, aniso: true }), glow: null, off: makeOffsets(ctx) }; }
export function freeStack(s) { free(s.comp); free(s.glow); free(s.off); }
/** Each level is drawn into a scratch texture and copied over: Android drivers refuse to draw into a texture that is being read, even another level of it. */
let mipTex = null;
function mips(t, tiles) {
  if (t.levels < 2) return; const c = tw(t.w), W = Math.max(1, t.w >> 1), H = Math.max(1, t.h >> 1); let x0 = 1e9, y0 = 1e9, x1 = -1, y1 = -1; if (!tiles.size) return;
  for (const q of tiles) { const x = q % c, y = q / c | 0; x0 = Math.min(x0, x); x1 = Math.max(x1, x); y0 = Math.min(y0, y); y1 = Math.max(y1, y); } const box = new Set(); for (let y = y0; y <= y1; y++) for (let x = x0; x <= x1; x++) box.add(y * c + x);
  if (!mipTex || mipTex.w !== W || mipTex.h !== H) { free(mipTex); mipTex = texture(W, H); }
  for (let l = 1; l < t.levels; l++) {
    const w = Math.max(1, t.w >> l), h = Math.max(1, t.h >> l), sx = w / t.w, sy = h / t.h, a = Math.floor(x0 * TILE * sx), b = Math.floor(y0 * TILE * sy), e = Math.min(w, Math.ceil((x1 + 1) * TILE * sx)), f = Math.min(h, Math.ceil((y1 + 1) * TILE * sy));
    target(mipTex); gl.viewport(0, 0, w, h); P.mip.use().tex('uSrc', t).i('uL', l - 1); quads(P.mip, box, t.w, t.h, l); gl.copyTexSubImage2D(gl.TEXTURE_2D, l, a, b, a, b, e - a, f - b);
  }
}
function strokeUniforms(c, st) {
  c.i('uSM', st ? st.sm : 0).i('uST', st && st.mask ? 1 : 0).tex('uStroke', st ? strokeTex : whiteTex);
  if (st) c.f('uSO', st.opacity).f4('uSC', [...st.color.slice(0, 3), 1]).i('uSCT', st.useCol ? 1 : 0).tex('uStrokeCol', st.useCol || st.sm === 3 ? strokeCol : whiteTex).i('uLock', st.lock ? 1 : 0).f('uMV', st.maskValue ?? 1).f('uBlurR', st.blurR || 1);
}
/** An adjustment set to change only the layer under it: that layer, or null when the adjustment works on everything below. */
export function belowOf(list, i) {
  if (list[i].type !== 'adjust' || !list[i].below) return null; const at = list[i].group || null;
  for (let k = i - 1; k >= 0; k--) { const l = list[k]; if (l.type === 'group' || (l.group || null) !== at) return null; if (l.type !== 'adjust') return l; if (!l.below) return null; } return null;
}
const luts = new Map(), lutOf = a => { if (!luts.has(a.id)) { const d = new Float32Array(1024); for (let i = 0; i < 256; i++) { for (let k = 0; k < 3; k++) d[i * 4 + k] = a.lut[k * 256 + i]; d[i * 4 + 3] = 1; } const t = texture(256, 1, gl.RGBA16F, { linear: true }); gl.activeTexture(gl.TEXTURE15); gl.bindTexture(gl.TEXTURE_2D, t); gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, 256, 1, gl.RGBA, gl.FLOAT, d); luts.set(a.id, t); } return luts.get(a.id); };
const ACE = { recolor: 1, hsl: 2, lut: 3, match: 4 }, Z4 = [0, 0, 0, 0];
function adjust(c, l) { const a = l.ace; c.f4('uAdj', l.adj || Z4).f4('uAdj2', l.adj2 || Z4).i('uAK', a ? ACE[a.kind] : 0).tex('uLut', a?.lut ? lutOf(a) : whiteTex); if (a) a.v.forEach((v, i) => c.f4('uA' + i, v)); }
/** The layer's own pixels with its private adjustments applied, before it is blended. */
let adjTmp = null;
function adjusted(c, l, own, src, st, tiles, w, h, T) {
  if (!adjTmp || adjTmp[0].w !== w || adjTmp[0].h !== h) { adjTmp?.forEach(free); adjTmp = [texture(w, h), texture(w, h)]; } let [a, b] = adjTmp;
  c.i('uOut', 1).i('uKind', src ? 1 : 2).tex('uSrc', src || whiteTex).tex('uMask', whiteTex); if (!src) c.f4('uSolid', [...l.fill.color, 1]); strokeUniforms(c, st?.layer === l.id && !st.mask ? st : null); target(a); quads(c, tiles, w, h);
  for (const x of own) { const m = x.mask && x.mask.on && T(x.mask.px); adjust(c, x); c.i('uOut', 5).i('uStraight', l.type === 'base' ? 1 : 0).f('uOpacity', x.opacity).i('uHasMask', m ? 1 : 0).tex('uMask', m || whiteTex).tex('uSrc', a); strokeUniforms(c, st?.layer === x.id ? st : null); target(b); quads(c, tiles, w, h); [a, b] = [b, a]; }
  return a;
}
// While a stroke is going on nothing below its layer changes, so that part is flattened once per tile and kept.
const under = { tex: null, st: null, ok: new Set() };
/** How many layers a stroke leaves untouched at the bottom. */
function below(list, st) {
  let k = list.findIndex(l => l.id === st.layer || (l.group && l.group === st.layer)); if (k < 0) return 0; const o = belowOf(list, k); if (o) k = list.indexOf(o); let n = 0; for (let i = 0; i < k; i++) if (list[i].visible && list[i].type !== 'group') n++; return n > 1 ? k : 0;
}
/** Flattens a texture's layers into stack.comp for the given tiles, with the stroke in progress on top of its layer. */
export function composite(tx, stack, tiles, st, only) {
  if (!tiles.size) return;
  const { w, h } = stack, c = P.comp; ensureShared(w, h); gl.disable(gl.BLEND);
  const groups = new Map(tx.layers.filter(l => l.type === 'group').map(l => [l.id, l])), T = id => E.px.get(id)?.tex;
  const glowAny = !only && tx.layers.some(l => l.glow && l.visible);
  const run = glow => {
    let [A, B] = accum; const bg = glow ? [0, 0, 0, 1] : [...tx.bg, tx.clear ? 0 : 1];
    c.use().tex('uDst', whiteTex).tex('uSrc', whiteTex).i('uOut', 0).i('uKind', 9).f4('uSolid', only ? [0, 0, 0, 0] : bg).i2('uDimI', w, h).tex('uOff', stack.off).i('uAlphaPaint', tx.alphaPaint ? 1 : 0); if (only) c.i('uOut', 4);
    const keep = st && !only && !glow ? below(tx.layers, st) : 0; let miss = tiles;
    if (keep) { if (under.st !== st) { under.st = st; under.ok.clear(); } if (!under.tex || under.tex.w !== w || under.tex.h !== h) { free(under.tex); under.tex = texture(w, h); under.ok.clear(); } miss = new Set([...tiles].filter(t => !under.ok.has(t))); }
    if (miss.size) { target(A); quads(c, miss, w, h); }
    let area = miss; // the tiles being worked on: first those the kept part lacks, then all
    let clipBase = null, seen = false;
    tx.layers.forEach((l, li) => {
      if (keep && li === keep) { if (miss.size) { copyTiles(A, under.tex, miss); for (const t of miss) under.ok.add(t); } A = under.tex; B = accum[0]; area = tiles; c.use().i2('uDimI', w, h).tex('uOff', stack.off); }
      if (l.type === 'group' || (only && !only.list.includes(l))) return;
      const g = l.group && groups.get(l.group); if (!l.clip) clipBase = l;
      if (!l.visible || (g && !g.visible) || belowOf(tx.layers, li)) return;
      if (l.clip && clipBase && !clipBase.visible) return;
      if (glow) { if (l.glow) seen = true; else if (!seen || l.blend || l.type === 'adjust') return; }
      const solid = l.type === 'fill' && l.fill.kind === 'solid', src = solid || l.type === 'adjust' ? null : T(l.px); if (!solid && l.type !== 'adjust' && !src) return;
      const own = tx.layers.filter((a, i) => a.visible && i > li && belowOf(tx.layers, i) === l && (!only || only.list.includes(a))), pre = own.length && area.size ? adjusted(c, l, own, src, st, area, w, h, T) : null; if (!area.size) return; c.i('uOut', only ? 4 : 0);
      c.i('uKind', l.type === 'base' ? 0 : solid && !pre ? 2 : l.type === 'adjust' ? 3 : 1).i('uGlow', glow ? (l.glow ? 2 : 1) : 0).i('uBlend', l.blend || 0)
        .f('uOpacity', l.opacity * (g ? g.opacity : 1));
      adjust(c, l); if (solid) c.f4('uSolid', [...l.fill.color, 1]);
      const M = l.mask && l.mask.on && T(l.mask.px), GM = g && g.mask && g.mask.on && T(g.mask.px);
      c.i('uHasMask', M ? 1 : 0).i('uHasG', GM ? 1 : 0).tex('uMask', M || whiteTex).tex('uGMask', GM || whiteTex);
      const cb = l.clip && clipBase !== l ? clipBase : null, cs = cb && cb.type !== 'base' && !(cb.type === 'fill' && cb.fill.kind === 'solid') && T(cb.px), cm = cb && cb.mask && cb.mask.on && T(cb.mask.px);
      c.i('uHasClip', cs ? 1 : 0).i('uHasClipMask', cm ? 1 : 0).f('uClipA', cb ? cb.opacity : 1).tex('uClip', cs || whiteTex).tex('uClipMask', cm || whiteTex);
      const onG = st?.mask && GM && st.layer === g.id; strokeUniforms(c, st && ((st.layer === l.id && !(pre && !st.mask)) || onG) ? st : null); if (onG) c.i('uST', 2);
      c.tex('uSrc', pre || src || whiteTex).tex('uDst', A); target(B); quads(c, area, w, h); [A, B] = [B, A === under.tex ? accum[1] : A];
    });
    if (only) { copyTiles(A, only.px.tex, tiles); only.px.touch(tiles); return; }
    const out = glow ? stack.glow : stack.comp;
    P.copy.use().tex('uSrc', A).tex('uOff', GL_NULL_OFF()).i('uUseOff', 0); target(out); quads(P.copy, tiles, w, h); mips(out, tiles);
  };
  run(false);
  if (glowAny) { if (!stack.glow) { stack.glow = texture(w, h, gl.RGBA8, { levels: levelsFor(w, h), linear: true, wrap: gl.REPEAT, aniso: true }); tiles = allTiles(w, h); } run(true); }
  else if (stack.glow) { free(stack.glow); stack.glow = null; }
}
/** Applies the finished stroke to its layer or mask. Uses the same shader as the preview, so nothing shifts on release. */
export function bake(px, tiles, st, stack) {
  if (!tiles.size) return; ensureShared(px.w, px.h); const c = P.comp, t = accum[0]; gl.disable(gl.BLEND);
  c.use().tex('uDst', whiteTex).i('uKind', 1).i2('uDimI', px.w, px.h).tex('uOff', stack.off).i('uOut', st.mask ? 2 : 1); strokeUniforms(c, st);
  c.tex('uSrc', st.mask ? whiteTex : px.tex).tex('uMask', st.mask ? px.tex : whiteTex); target(t); quads(c, tiles, px.w, px.h);
  copyTiles(t, px.tex, tiles); px.touch(tiles);
}
export function copyTiles(src, dst, tiles) { gl.disable(gl.BLEND); const c = P.fetch.use().tex('uSrc', src); target(dst); quads(c, tiles, dst.w, dst.h); }

/* ---------- strokes ---------- */
export const strokeTextures = () => ({ strokeTex, strokeCol });
/** from: a texture to start the colour buffer with (the blur brush reads its surroundings from there). */
export function strokeBegin(w, h, useCol, from) {
  ensureStroke(w, h); clearTex(strokeTex);
  if (useCol) { if (!strokeCol) strokeCol = texture(w, h); if (from) copyTiles(from, strokeCol, allTiles(w, h)); else clearTex(strokeCol); }
}
let stamp = new Uint32Array(0), stampN = 0;
function gather(ctx, dabs) {
  const m = ctx.model, list = []; if (stamp.length !== m.nt) { stamp = new Uint32Array(m.nt); stampN = 0; } stampN++;
  for (const d of dabs) {
    const r = Math.max(d.ra, d.rb) * (ctx.tip ? 1.5 : 1.03), a = d.a, b = d.b;
    m.queryBox([Math.min(a[0], b[0]) - r, Math.min(a[1], b[1]) - r, Math.min(a[2], b[2]) - r], [Math.max(a[0], b[0]) + r, Math.max(a[1], b[1]) + r, Math.max(a[2], b[2]) + r], t => {
      if (stamp[t] !== stampN && ctx.accepts(t)) { stamp[t] = stampN; list.push(t); }
    });
  }
  return list;
}
/** Triangles reachable from the touched point over the surface, inside the brush. These are painted no matter where the
 *  camera is, so a stroke wraps around the form; loose parts nearby are only painted where they can be seen. */
function connected(ctx, dabs, list) {
  const m = ctx.model, seen = new Set(), q = []; for (const d of dabs) if (d.tri >= 0 && stamp[d.tri] === stampN && !seen.has(d.tri)) { seen.add(d.tri); q.push(d.tri); }
  while (q.length) { const t = q.pop(); for (let k = 0; k < 3; k++) { const e = t * 3 + k; for (let f = m.ring[e]; f !== e; f = m.ring[f]) { const u = f / 3 | 0; if (stamp[u] === stampN && !seen.has(u)) { seen.add(u); q.push(u); } } } }
  return seen;
}
/** Tiles a brush sphere can reach inside one triangle: the UV gradient tells how far r spreads in the texture. */
function dabTiles(tiles, w, h, geo, dabs) {
  for (let i = 0; i < geo.length; i += 30) {
    const u = [geo[i + 6], geo[i + 16], geo[i + 26]], v = [geo[i + 7], geo[i + 17], geo[i + 27]]; let u0 = Math.min(...u), u1 = Math.max(...u), v0 = Math.min(...v), v1 = Math.max(...v);
    if ((u1 - u0) * w > TILE || (v1 - v0) * h > TILE) {
      const A = [geo[i], geo[i + 1], geo[i + 2]], e1 = sub([geo[i + 10], geo[i + 11], geo[i + 12]], A), e2 = sub([geo[i + 20], geo[i + 21], geo[i + 22]], A), n = cross(e1, e2), nn = dot(n, n) || 1;
      const g1 = cross(e2, n).map(x => x / nn), g2 = cross(n, e1).map(x => x / nn); // barycentric gradients
      const gu = g1.map((x, k) => x * (u[1] - u[0]) + g2[k] * (u[2] - u[0])), gv = g1.map((x, k) => x * (v[1] - v[0]) + g2[k] * (v[2] - v[0]));
      let a0 = 9, a1 = -9, b0 = 9, b1 = -9;
      for (const d of dabs) for (const [p, r] of [[d.a, d.ra], [d.b, d.rb]]) { const q = sub(p, A), x = u[0] + dot(q, gu), y = v[0] + dot(q, gv), R = r * 1.5, ru = Math.hypot(...gu) * R, rv = Math.hypot(...gv) * R; a0 = Math.min(a0, x - ru); a1 = Math.max(a1, x + ru); b0 = Math.min(b0, y - rv); b1 = Math.max(b1, y + rv); }
      u0 = Math.max(u0, a0); u1 = Math.min(u1, a1); v0 = Math.max(v0, b0); v1 = Math.min(v1, b1); if (u0 > u1 || v0 > v1) continue;
    }
    markUV(tiles, w, h, u0, v0, u1, v1);
  }
}
function flatGeo(ctx, dabs) { // 2D view without a selection: one quad around the dabs
  let x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9; const asp = ctx.w / ctx.h;
  for (const d of dabs) for (const [p, r] of [[d.a, d.ra * 1.5], [d.b, d.rb * 1.5]]) { x0 = Math.min(x0, p[0] - r); y0 = Math.min(y0, p[1] - r); x1 = Math.max(x1, p[0] + r); y1 = Math.max(y1, p[1] + r); }
  const o = []; for (const [x, y] of [[x0, y0], [x1, y0], [x0, y1], [x1, y0], [x1, y1], [x0, y1]]) o.push(x, y, 0, 0, 0, 1, x / asp, y, 0.5, 1); return new Float32Array(o);
}
/** dabs: [{a,b,ra,rb,n,t,flow,occ}]. Round brushes at full flow are swept capsules, so lines are perfectly smooth. */
export function strokeDabs(ctx, dabs, br, view, tiles) {
  const touched = new Set(); ctx.tip = br.tip;
  for (let i = 0; i < dabs.length; i += MAXD) {
    const g = dabs.slice(i, i + MAXD), list = ctx.flat ? null : gather(ctx, g), geo = ctx.flat ? (ctx.flatSel ? geometry(ctx, ctx.flatSel, true) : flatGeo(ctx, g)) : geometry(ctx, list, false, connected(ctx, g, list)); if (!geo.length) continue;
    if (ctx.flat) for (const d of g) { const r = Math.max(d.ra, d.rb) * 1.5, asp = ctx.w / ctx.h; markUV(touched, ctx.w, ctx.h, (Math.min(d.a[0], d.b[0]) - r) / asp, Math.min(d.a[1], d.b[1]) - r, (Math.max(d.a[0], d.b[0]) + r) / asp, Math.max(d.a[1], d.b[1]) + r); }
    else dabTiles(touched, ctx.w, ctx.h, geo, g);
    const A = new Float32Array(MAXD * 4), B = A.slice(), N = A.slice(), T = A.slice();
    g.forEach((d, k) => { A.set([...d.a, d.ra], k * 4); B.set([...d.b, d.rb], k * 4); N.set([...d.n, d.occ && view ? 1 : 0], k * 4); T.set([...(d.t || [1, 0, 0]), d.flow ?? 1], k * 4); });
    const full = !br.tip && g.every(d => (d.flow ?? 1) >= 1);
    gl.enable(gl.BLEND); if (full) { gl.blendEquation(gl.MAX); gl.blendFunc(gl.ONE, gl.ONE); } else { gl.blendEquation(gl.FUNC_ADD); gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_COLOR); }
    target(strokeTex); P.dab.use().f4v('uA', A).f4v('uB', B).f4v('uN', N).f4v('uT', T).i('uCount', g.length).i('uTip', br.tip ? 1 : 0).i('uFace', ctx.flat ? 0 : 1).f('uHard', clamp(br.hardness, 0, 1)).f('uSize', ctx.model.size).f('uBias', 0).tex('uAlpha', br.tip || whiteTex).tex('uDepth', view?.depth || whiteTex);
    if (view) P.dab.m4('uVP', view.vp).f2('uNF', view.near, view.far);
    drawGeo(geo); gl.blendEquation(gl.FUNC_ADD); gl.disable(gl.BLEND);
    if (br.project) { target(strokeCol); P.proj.use().m4('uVP', br.project.vp).m3('uM', br.project.m).tex('uImg', br.project.tex); drawGeo(geo); }
  }
  for (const t of touched) tiles.add(t); return touched;
}
export function strokeFill(ctx, tris, tiles, grad) {
  const geo = geometry(ctx, tris); geoTiles(tiles, ctx.w, ctx.h, geo); gl.disable(gl.BLEND);
  target(strokeTex); P.fill.use().i('uMode', 0); drawGeo(geo);
  if (grad) { target(strokeCol); P.fill.i('uMode', grad.radial ? 2 : 1).f3('uGA', grad.a).f3('uGB', grad.b).f4('uC0', grad.c0).f4('uC1', grad.c1); drawGeo(geo); }
}
export function strokeProjectAll(ctx, tris, tiles, project, view) { // stamp a whole reference image onto everything visible
  const geo = geometry(ctx, tris); geoTiles(tiles, ctx.w, ctx.h, geo); gl.disable(gl.BLEND);
  target(strokeCol); P.proj.use().m4('uVP', project.vp).m3('uM', project.m).tex('uImg', project.tex); drawGeo(geo);
  for (let i = 8; i < geo.length; i += 10) geo[i] = 0; const big = ctx.model.size * 4, c = ctx.model.center, A = new Float32Array(MAXD * 4), N = A.slice(), T = A.slice(); A.set([...c, big]); N.set([...view.dir, 1]); T.set([1, 0, 0, 1]);
  target(strokeTex); P.dab.use().f4v('uA', A).f4v('uB', A).f4v('uN', N).f4v('uT', T).i('uCount', 1).i('uTip', 0).i('uFace', 1).f('uHard', 1).f('uSize', ctx.model.size).f('uBias', ctx.model.size * 0.004).tex('uAlpha', whiteTex).tex('uDepth', view.depth).m4('uVP', view.vp).f2('uNF', view.near, view.far);
  drawGeo(geo);
}
export function strokeMaskUpload(w, h, data, tiles) { // flood fill result
  const t = texture(w, h, gl.R8); gl.bindTexture(gl.TEXTURE_2D, t); gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, w, h, gl.RED, gl.UNSIGNED_BYTE, data);
  copyTiles(t, strokeTex, tiles); free(t);
}
export function smudge(ctx, px, dab, capture, shift, strength, hard, view, tiles, before) {
  const list = gather(ctx, [dab]), geo = geometry(ctx, list), mine = new Set(); if (!geo.length) return mine; dabTiles(mine, ctx.w, ctx.h, geo, [dab]); before(mine);
  ensureShared(px.w, px.h); gl.disable(gl.BLEND); target(accum[0]);
  P.smudge.use().m4('uVP', view.vp).tex('uImg', capture).tex('uSrc', px.tex).tex('uDepth', view.depth).f2('uNF', view.near, view.far).f2('uShift', shift[0], shift[1]).f4('uA0', [...dab.a, dab.ra]).f4('uN0', [...dab.n, 1]).f('uK', strength).f('uHard', hard).f('uSize', ctx.model.size); drawGeo(geo);
  // copy back only the texels that belong to these triangles
  target(px.tex); P.copyGeo ||= program(VS_GEO, `uniform sampler2D uSrc;out vec4 o;void main(){o=texelFetch(uSrc,ivec2(gl_FragCoord.xy),0);}`); P.copyGeo.use().tex('uSrc', accum[0]); drawGeo(geo);
  px.touch(mine); for (const t of mine) tiles.add(t); return mine;
}

/* ---------- generated layers ---------- */
export const GENS = { gradient: 1, noise: 2, cells: 3, image: 4, stripes: 5, checker: 6, dots: 7, grid: 8, hex: 9, edges: 10, ao: 11, light: 12, cavity: 13, wear: 14 };
export function generate(ctx, px, g, imgTex) {
  const m = ctx.model, a = (g.angle || 0) * Math.PI / 180, dir = [Math.sin(a), Math.cos(a), 0]; gl.disable(gl.BLEND); px.clear(0);
  P.gen.use().i('uGen', GENS[g.kind]).i('uProj', g.uv ? 0 : 1).i('uInv', g.invert ? 1 : 0).i('uMaskOut', px.ch === 1 ? 1 : 0).f('uScale', g.scale ?? 4).f('uRot', a).f('uLo', g.lo ?? 0).f('uHi', g.hi ?? 1).f('uSeed', g.seed || 0)
    .f('uSize', m.size).f3('uLoB', m.lo).f3('uHiB', m.hi).f3('uDir', dir).f4('uC0', g.c0 || [0, 0, 0, 1]).f4('uC1', g.c1 || [1, 1, 1, 1]).tex('uImg', imgTex || whiteTex).f('uAsp', imgTex ? imgTex.w / imgTex.h : 1).f2('uOffs', g.ox || 0, g.oy || 0);
  target(px.tex); drawGeo(geometry(ctx, ctx.tris())); px.touchAll();
}
/** Copies a layer to another size; the seam padding is baked in first so island borders stay solid. */
export function resample(src, dst, off) {
  gl.disable(gl.BLEND); const t = texture(src.w, src.h, src.ch === 1 ? gl.R8 : gl.RGBA8, { linear: true, levels: levelsFor(src.w, src.h) });
  target(t); P.copy.use().tex('uSrc', src.tex).tex('uOff', off || GL_NULL_OFF()).i('uUseOff', off && !src.straight ? 1 : 0); quads(P.copy, allTiles(src.w, src.h), src.w, src.h);
  gl.activeTexture(gl.TEXTURE15); gl.bindTexture(gl.TEXTURE_2D, t); gl.generateMipmap(gl.TEXTURE_2D);
  target(dst.tex); P.copy.use().tex('uSrc', t).tex('uOff', GL_NULL_OFF()).i('uUseOff', 0); quads(P.copy, allTiles(dst.w, dst.h), dst.w, dst.h); free(t); dst.touchAll();
}
export function shrink(src, max) { // a small mipmapped copy for textures that are not being painted
  const k = Math.min(1, max / Math.max(src.w, src.h)), w = Math.max(1, Math.round(src.w * k)), h = Math.max(1, Math.round(src.h * k)), t = texture(w, h, gl.RGBA8, { levels: levelsFor(w, h), linear: true, wrap: gl.REPEAT, aniso: true });
  gl.disable(gl.BLEND); target(t); P.copy.use().tex('uSrc', src).tex('uOff', GL_NULL_OFF()).i('uUseOff', 0); quads(P.copy, allTiles(w, h), w, h);
  gl.activeTexture(gl.TEXTURE15); gl.bindTexture(gl.TEXTURE_2D, t); gl.generateMipmap(gl.TEXTURE_2D); return t;
}
export function pixel(tex, u, v) {
  const o = new Uint8Array(4); target(tex); const f = x => x - Math.floor(x);
  gl.readPixels(Math.min(tex.w - 1, Math.floor(f(u) * tex.w)), Math.min(tex.h - 1, Math.floor(f(v) * tex.h)), 1, 1, gl.RGBA, gl.UNSIGNED_BYTE, o); return [o[0] / 255, o[1] / 255, o[2] / 255, o[3] / 255];
}
export function readAll(tex, w, h, level = 0) { const o = new Uint8Array(w * h * 4); target(tex, level); gl.readPixels(0, 0, w, h, gl.RGBA, gl.UNSIGNED_BYTE, o); return o; }
let thumbT;
export function thumb(tex, canvas, off) {
  const n = canvas.width; if (!thumbT || thumbT.w !== n) { free(thumbT); thumbT = texture(n, n); }
  gl.disable(gl.BLEND); target(thumbT); P.copy.use().tex('uSrc', tex).tex('uOff', off || GL_NULL_OFF()).i('uUseOff', off ? 1 : 0); quads(P.copy, allTiles(n, n), n, n);
  const d = readAll(thumbT, n, n), im = new ImageData(n, n), R = tex.fmt === gl.R8;
  for (let y = 0; y < n; y++) for (let x = 0; x < n; x++) { const s = ((n - 1 - y) * n + x) * 4, o = (y * n + x) * 4, a = R ? 255 : d[s + 3]; for (let k = 0; k < 3; k++) im.data[o + k] = R ? d[s] : a ? Math.min(255, d[s + k] * (off ? 255 / a : 1)) : 0; im.data[o + 3] = off || R ? a : 255; }
  canvas.getContext('2d').putImageData(im, 0, 0);
}

/** Emission with the glow of the colour layers added, at the emission texture's size. */
export function addGlow(em, glows, w, h) {
  const t = texture(w, h); target(t); gl.clearColor(0, 0, 0, 1); gl.clear(gl.COLOR_BUFFER_BIT); gl.enable(gl.BLEND); gl.blendFunc(gl.ONE, gl.ONE); P.copy.use().tex('uOff', GL_NULL_OFF()).i('uUseOff', 0);
  for (const s of [em, ...glows]) if (s) { P.copy.tex('uSrc', s); quads(P.copy, allTiles(w, h), w, h); }
  gl.disable(gl.BLEND); return t;
}
