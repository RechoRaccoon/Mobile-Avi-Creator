// Reference images: add, pick from, move, scale, reopen; then paint through one and stamp it.
const { line, OUT } = require('./lib'), { execFileSync } = require('child_process');
module.exports = async t => {
  execFileSync('python3', ['-c', `
import sys
from PIL import Image
i=Image.new('RGB',(200,200),(255,0,0)); i.paste((0,255,0),(100,0,200,100)); i.paste((0,0,255),(0,100,100,200)); i.paste((255,255,0),(100,100,200,200)); i.save(sys.argv[1])`, OUT + '/quad.png']);
  await t.demo(); await t.key('refs'); const [fc] = await Promise.all([t.p.waitForEvent('filechooser'), t.p.locator('#pop .chips button').first().click()]); await fc.setFiles(OUT + '/quad.png'); await t.sleep(400); await t.shot('added'); await t.key('refs');
  const R = () => t.ev(() => { const r = app.S.p.refs[0]; return [r.x, r.y, r.w, r.rot]; }); const [x, y, w] = await R(); t.ok(w > 100, 'image appears', [x, y, w]);
  await t.drag(line([x, y], [x - 60, y + 40])); const b = await R(); t.ok(t.near(b.slice(0, 2), [x - 60, y + 40], 3) && await t.ev(() => app.D.H.at) === 0, 'one finger moves it without painting', b);
  await t.multi(Array.from({ length: 9 }, (_, i) => [[b[0] - 30 - i * 2, b[1]], [b[0] + 30 + i * 2, b[1]]])); const c = await R(); t.ok(c[2] > w * 1.3, 'two fingers scale it', [w, c]);
  await t.tool('pick'); const q = c[2] / 4; await t.drag([[c[0] - q, c[1] + q]]); t.ok(t.near(await t.ev(() => app.K.T.color), [0, 0, 1], 0.02), 'the picker reads the image', await t.ev(() => app.K.T.color));
  await t.ev(async () => { const id = app.S.p.id; await app.D.closeProject(); await app.UI.openProject(id); }); await t.idle(); await t.sleep(300); t.ok(t.near(await R(), c, 1) && await t.p.locator('#refs .ref img').count() === 1, 'reopens where it was');
  // over the belly, a quarter turn clockwise: top left shows the image's bottom left
  await t.ev(() => { Object.assign(app.S.p.refs[0], { x: 200, y: 430, w: 90, rot: Math.PI / 2 }); }); await t.key('refs'); await t.btn('paint through'); await t.shot('stencil'); await t.key('refs'); await t.ev(() => { app.K.T.brush.size = 0.05; });
  for (const dy of [-30, -10, 10, 30]) await t.drag(line([150, 430 + dy], [250, 430 + dy])); await t.ev(() => { app.S.p.refs[0].vis = false; }); const see = async () => { const o = []; for (const [a, b] of [[-20, -20], [20, -20], [-20, 20], [20, 20]]) o.push(await t.at(200 + a, 430 + b)); return o; }, want = [[0, 0, 255], [255, 0, 0], [255, 255, 0], [0, 255, 0]]; await t.shot('painted');
  const s = await see(); t.ok(s.every((v, i) => t.near(v, want[i], 6)), 'painting through puts the image where it was seen', s); t.ok(t.near(await t.at(200 - 55, 430), [237, 230, 224]), 'and nothing outside it', await t.at(145, 430));
  for (let i = 0; i < 4; i++) await t.ev(() => app.D.H.run(-1)); await t.idle(); await t.ev(() => { app.S.p.refs[0].vis = true; app.K.T.stencil = null; }); await t.key('refs'); await t.btn('stamp'); await t.idle(); await t.key('refs'); await t.ev(() => { app.S.p.refs[0].vis = false; }); const u = await see(); await t.shot('stamped'); t.ok(u.every((v, i) => t.near(v, want[i], 6)), 'stamp puts the whole image down', u);
};
