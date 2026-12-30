// Worker: turns raw pixels into a JPEG, so recording the timelapse never holds up painting.
onmessage = async ({ data: { id, w, h, px, q } }) => {
  try { const c = new OffscreenCanvas(w, h); c.getContext('2d').putImageData(new ImageData(new Uint8ClampedArray(px), w, h), 0, 0); postMessage({ id, blob: await c.convertToBlob({ type: 'image/jpeg', quality: q }) }); }
  catch (e) { postMessage({ id, error: e.message }); }
};
