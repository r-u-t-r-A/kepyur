// The desktop app's navigator.usb (?native): the adapters kp_desktop sees plugged in ("usb" events from the radio,
// on connect and on every change), with the connect / disconnect events app.svelte.js listens for. There is no
// pairing: requestDevice() just returns the adapter that is plugged in. On Windows each device also has its driver
// ({driver: 'winusb'|'wifi'|'none'|'blocked'|'error', instance}: lib/driver.js), and "change" fires with the whole
// list whenever it changes (a driver too).

/** radio: lib/radio.js's; waitMs: how long getDevices() waits for the first list. */
export function createNativeUsb(radio, { waitMs = 3000 } = {}) {
  const listeners = { connect: [], disconnect: [], change: [] };
  let devices = null; // null until the first list came
  let waiters = [];
  const fire = (type, device) => listeners[type].forEach((fn) => fn({ device }));

  radio.on('usb', (e) => {
    const prev = devices;
    devices = e.devices ?? [];
    if (prev) {
      const ids = (l) => new Set(l.map((d) => d.id));
      const before = ids(prev), now = ids(devices);
      prev.filter((d) => !now.has(d.id)).forEach((d) => fire('disconnect', d));
      devices.filter((d) => !before.has(d.id)).forEach((d) => fire('connect', d));
    }
    listeners.change.forEach((fn) => fn({ devices }));
    waiters.forEach((r) => r());
    waiters = [];
  });

  const usb = {
    async getDevices() {
      if (!devices) await new Promise((r) => { waiters.push(r); setTimeout(r, waitMs); });
      return devices ?? [];
    },
    async requestDevice() {
      const [d] = await usb.getDevices();
      if (!d) throw Object.assign(new Error('no adapter plugged in'), { name: 'NotFoundError' });
      return d;
    },
    addEventListener(t, fn) { listeners[t]?.push(fn); },
    removeEventListener(t, fn) { if (listeners[t]) listeners[t] = listeners[t].filter((f) => f !== fn); },
  };
  return usb;
}
