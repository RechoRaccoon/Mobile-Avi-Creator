// WebGL2 plumbing.
export let gl, HALF = false, ANISO = null;
export function initGL(canvas) {
  gl = canvas.getContext('webgl2', { antialias: true, alpha: false, depth: true, stencil: false, powerPreference: 'high-performance', preserveDrawingBuffer: false });
  if (!gl) throw new Error('WebGL2 is not available');
  HALF = !!gl.getExtension('EXT_color_buffer_float') || !!gl.getExtension('EXT_color_buffer_half_float');
  ANISO = gl.getExtension('EXT_texture_filter_anisotropic');
  gl.pixelStorei(gl.UNPACK_ALIGNMENT, 1); gl.pixelStorei(gl.PACK_ALIGNMENT, 1);
  gl.pixelStorei(gl.UNPACK_COLORSPACE_CONVERSION_WEBGL, gl.NONE);
  gl.disable(gl.DITHER);
  return gl;
}
const HEAD = '#version 300 es\nprecision highp float;precision highp int;precision highp sampler2D;precision highp isampler2D;\n';
/** What a sampler reads until it is given a texture. Leftovers in a slot can be the texture being drawn into, or of the wrong kind, and Android then skips the draw. */
export const blank = { float: null, int: null };
export function program(vs, fs) {
  const p = gl.createProgram();
  for (const [type, src] of [[gl.VERTEX_SHADER, vs], [gl.FRAGMENT_SHADER, fs]]) {
    const s = gl.createShader(type); gl.shaderSource(s, HEAD + src); gl.compileShader(s);
    if (!gl.getShaderParameter(s, gl.COMPILE_STATUS) && !gl.isContextLost()) throw new Error(gl.getShaderInfoLog(s) + '\n' + src);
    gl.attachShader(p, s);
  }
  gl.linkProgram(p);
  if (!gl.getProgramParameter(p, gl.LINK_STATUS) && !gl.isContextLost()) throw new Error(gl.getProgramInfoLog(p));
  const u = {}, n = gl.getProgramParameter(p, gl.ACTIVE_UNIFORMS) || 0; let unit = 0;
  gl.useProgram(p);
  const units = {}, kinds = [];
  for (let i = 0; i < n; i++) {
    const a = gl.getActiveUniform(p, i), name = a.name.replace('[0]', ''); u[name] = gl.getUniformLocation(p, a.name);
    if (a.type === gl.SAMPLER_2D || a.type === gl.INT_SAMPLER_2D) { gl.uniform1i(u[name], unit); kinds.push(a.type === gl.SAMPLER_2D ? 'float' : 'int'); units[name] = unit++; }
  }
  const set = (f, name, ...v) => u[name] && f.call(gl, u[name], ...v);
  return {
    p, u, use() { gl.useProgram(p); kinds.forEach((k, i) => { gl.activeTexture(gl.TEXTURE0 + i); gl.bindTexture(gl.TEXTURE_2D, blank[k]); }); return this; },
    i(n, v) { set(gl.uniform1i, n, v); return this; }, f(n, v) { set(gl.uniform1f, n, v); return this; },
    f2(n, a, b) { set(gl.uniform2f, n, a, b); return this; }, f3(n, v) { set(gl.uniform3f, n, v[0], v[1], v[2]); return this; },
    f4(n, v) { set(gl.uniform4f, n, v[0], v[1], v[2], v[3] ?? 1); return this; }, i2(n, a, b) { set(gl.uniform2i, n, a, b); return this; },
    m4(n, m) { set(gl.uniformMatrix4fv, n, false, m); return this; }, m3(n, m) { set(gl.uniformMatrix3fv, n, false, m); return this; },
    f4v(n, v) { set(gl.uniform4fv, n, v); return this; },
    tex(n, t) { if (n in units) { gl.activeTexture(gl.TEXTURE0 + units[n]); gl.bindTexture(gl.TEXTURE_2D, t || blank[kinds[units[n]]]); } return this; },
  };
}
export function texture(w, h, fmt = gl.RGBA8, { levels = 1, linear = false, wrap = gl.CLAMP_TO_EDGE, aniso = false } = {}) {
  const t = gl.createTexture(); gl.activeTexture(gl.TEXTURE15); gl.bindTexture(gl.TEXTURE_2D, t);
  gl.texStorage2D(gl.TEXTURE_2D, levels, fmt, w, h);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, linear ? gl.LINEAR : gl.NEAREST);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, levels > 1 ? gl.LINEAR_MIPMAP_LINEAR : linear ? gl.LINEAR : gl.NEAREST);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, wrap); gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, wrap);
  if (aniso && ANISO) gl.texParameterf(gl.TEXTURE_2D, ANISO.TEXTURE_MAX_ANISOTROPY_EXT, 8);
  t.w = w; t.h = h; t.fmt = fmt; t.levels = levels; t.fbo = [];
  return t;
}
export const levelsFor = (w, h) => Math.floor(Math.log2(Math.max(w, h))) + 1;
export function target(t, level = 0) {
  if (!t) { gl.bindFramebuffer(gl.FRAMEBUFFER, null); return; }
  let f = t.fbo[level];
  if (f) gl.bindFramebuffer(gl.FRAMEBUFFER, f);
  else {
    f = t.fbo[level] = gl.createFramebuffer(); gl.bindFramebuffer(gl.FRAMEBUFFER, f);
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, t, level);
    if (t.depth) gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.DEPTH_ATTACHMENT, gl.TEXTURE_2D, t.depth, 0);
  }
  gl.viewport(0, 0, Math.max(1, t.w >> level), Math.max(1, t.h >> level));
}
export function free(t) { if (!t) return; for (const f of t.fbo) if (f) gl.deleteFramebuffer(f); if (t.depth) free(t.depth); gl.deleteTexture(t); }
export function depthTarget(w, h, fmt = gl.RGBA8, linear = false) {
  const t = texture(w, h, fmt, { linear }); t.depth = texture(w, h, gl.DEPTH_COMPONENT24); return t;
}
