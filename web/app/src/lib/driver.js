// The adapter's driver on Windows (the desktop app only): kp_desktop reports each adapter's driver with the adapter
// list (lib/nativeusb.js), and "driver status|install|repair|undo" runs Kepyur-driver.exe (native/tools/kp_driver.cpp),
// which answers with a JSON result. Elsewhere (Linux, the web version) devices carry no driver and none is needed.
//   driver: 'winusb' (ready) | 'wifi' (Windows' Wi-Fi driver) | 'none' (no driver) | 'blocked' (no driver: a new port
//   while Kepyur's lock is on) | 'error' (WinUSB with a problem)

/** The adapters that cannot be opened until the driver is set up. */
export const needingDriver = (devices) => (devices ?? []).filter((d) => d.driver && d.driver !== 'winusb');

/** The action that sets them up: repair when one is blocked (an old Kepyur's lock: it comes off), else install
 *  (Kepyur-driver does the same for both). */
export const driverAction = (devices) => (needingDriver(devices).some((d) => d.driver === 'blocked') ? 'repair' : 'install');

/** Kepyur-driver's result, or what to say when there is none (not Windows, an old kp_desktop). */
export function parseDriver(text) {
  try {
    const r = JSON.parse(text);
    if (r && typeof r === 'object') {
      return { ok: !!r.ok, msg: r.msg ?? '', reboot: !!r.reboot, log: r.log ?? '', adapters: r.adapters ?? [],
        lock: r.lock ?? { on: false, ours: [], lost: false }, setupapi: r.setupapi ?? '' };
    }
  } catch {}
  return { ok: false, msg: text || 'no answer', reboot: false, log: '', adapters: [], lock: { on: false, ours: [], lost: false }, setupapi: '' };
}

/** Words for an adapter's driver state; pkg false: WinUSB, but not Kepyur's package (Zadig's, an older Kepyur's). */
export function driverWords(driver, pkg) {
  switch (driver) {
    case 'winusb': return pkg === false ? 'WinUSB, but one Windows may swap back: set it up again' : 'Ready (WinUSB)';
    case 'wifi': return "Windows' Wi-Fi driver: needs setting up";
    case 'blocked': return 'No driver: Windows is blocked from installing one';
    case 'error': return 'WinUSB with a problem (Windows wanted another driver): set it up again';
    case 'none': return 'No driver: needs setting up';
    default: return '';
  }
}

// native/tools/windrv_logic.h kAdapters' names
const MODELS = { '2357:0115': 'TP-Link Archer T4U v3', '2357:012d': 'TP-Link Archer T3U', '2357:0138': 'TP-Link Archer T3U Plus',
  '0bda:b812': 'Cudy WU1400 / RTL8812BU' };
const hex4 = (n) => (n ?? 0).toString(16).padStart(4, '0');
/** "TP-Link Archer T3U Plus (2357:0138)" */
export const adapterName = (d) => `${MODELS[`${hex4(d.vendorId)}:${hex4(d.productId)}`] ?? 'Adapter'} (${hex4(d.vendorId)}:${hex4(d.productId)})`;
