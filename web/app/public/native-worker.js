// The desktop app's stand-in for worker.js (?native): the radio is native/tools/kp_desktop.cpp, reached over a
// WebSocket on the page's own origin, instead of kepyur.wasm. Same messages to and from the page (lib/radio.js):
//   page -> worker: {t:'cmd', text}, {t:'canvas', canvas}
//   worker -> page: {t:'ready'}, {t:'fatal', msg}, {t:'ev', json}, {t:'painted', n, ms}, {t:'log', text}
// Frames come as binary messages (u32 width, u32 height, f64 Date.now() ms, then RGBA) and are drawn here, on the
// video's OffscreenCanvas; each is acked ("ack MS") so the next one is sent.
const video = { canvas: null, ctx: null, n: 0, ms: 0, since: 0 };
const pending = []; // commands before the socket is open
let ws = null;
let up = false;

function draw(buf) {
  const dv = new DataView(buf);
  const w = dv.getUint32(0, true), h = dv.getUint32(4, true), ts = dv.getFloat64(8, true);
  let shown = 0;
  if (video.ctx && buf.byteLength >= 16 + w * h * 4) {
    if (video.canvas.width !== w || video.canvas.height !== h) {
      video.canvas.width = w;
      video.canvas.height = h;
    }
    video.ctx.putImageData(new ImageData(new Uint8ClampedArray(buf, 16, w * h * 4), w, h), 0, 0);
    shown = Math.max(Date.now() - ts, 0.01);
    video.n++;
    video.ms += shown;
  }
  ws.send(`ack ${shown}`);
  const now = performance.now();
  if (now - video.since > 1000) {
    self.postMessage({ t: 'painted', n: video.n, ms: video.n ? video.ms / video.n : 0 });
    video.n = 0;
    video.ms = 0;
    video.since = now;
  }
}

function connect() {
  ws = new WebSocket(new URL('/ws', self.location.href.replace(/^http/, 'ws')));
  ws.binaryType = 'arraybuffer';
  ws.onopen = () => {
    up = true;
    for (const t of pending.splice(0)) ws.send(`cmd ${t}`);
    self.postMessage({ t: 'ready' });
  };
  ws.onmessage = ({ data }) => {
    if (typeof data !== 'string') return draw(data);
    if (data.startsWith('{"ev":"log"')) return self.postMessage({ t: 'log', text: JSON.parse(data).text });
    self.postMessage({ t: 'ev', json: data });
  };
  ws.onclose = () => {
    const was = up;
    up = false;
    self.postMessage({ t: 'fatal', msg: was ? 'the desktop receiver (kp_desktop) closed' : 'could not reach the desktop receiver (kp_desktop)' });
  };
}

self.onmessage = ({ data: m }) => {
  if (m.t === 'cmd') {
    if (up) ws.send(`cmd ${m.text}`);
    else pending.push(m.text);
  } else if (m.t === 'canvas') {
    video.canvas = m.canvas;
    video.ctx = m.canvas.getContext('2d', { alpha: false, desynchronized: true });
  }
};

connect();
