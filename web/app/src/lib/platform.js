// Which computer the page runs on, for the help that is only right on one of them (the Troubleshooting section): the
// desktop app's window is a browser on the same machine, so this holds for it too.
/** 'windows' | 'linux' | 'mac' | 'android' | 'chromeos' | 'other', from a navigator (userAgentData first). */
export function osOf(nav = globalThis.navigator) {
  const p = `${nav?.userAgentData?.platform ?? ''} ${nav?.platform ?? ''} ${nav?.userAgent ?? ''}`.toLowerCase();
  if (p.includes('android')) return 'android';
  if (p.includes('cros') || p.includes('chrome os')) return 'chromeos';
  if (p.includes('win')) return 'windows';
  if (p.includes('mac')) return 'mac';
  if (p.includes('linux') || p.includes('x11')) return 'linux';
  return 'other';
}
