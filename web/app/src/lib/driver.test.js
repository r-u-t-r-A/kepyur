// The Windows driver setup's page side: which adapters need it, which action, Kepyur-driver's result.
import { test, expect } from 'vitest';
import { needingDriver, driverAction, parseDriver, driverWords, adapterName } from './driver.js';

test('needing_driver', () => {
  expect(needingDriver([{ id: 'a' }])).toEqual([]); // Linux / web: no driver field, nothing to set up
  expect(needingDriver([{ driver: 'winusb' }, { driver: 'wifi' }]).map((d) => d.driver)).toEqual(['wifi']);
  expect(needingDriver(undefined)).toEqual([]);
});

test('driver_action', () => {
  expect(driverAction([{ driver: 'wifi' }])).toBe('install');
  expect(driverAction([{ driver: 'winusb' }, { driver: 'blocked' }])).toBe('repair');
  expect(driverAction([])).toBe('install');
});

test('parse_driver', () => {
  const r = parseDriver('{"ok":true,"msg":"WinUSB is set up","reboot":false,"log":"C:\\\\k.log","adapters":[{"state":"winusb"}],"lock":{"on":true,"ours":["USB\\\\VID_2357&PID_0138"],"lost":false},"setupapi":""}');
  expect(r.ok).toBe(true);
  expect(r.log).toBe('C:\\k.log');
  expect(r.lock.ours).toEqual(['USB\\VID_2357&PID_0138']);
  const bad = parseDriver('timeout: driver');
  expect(bad.ok).toBe(false);
  expect(bad.msg).toBe('timeout: driver');
});

test('words_and_names', () => {
  expect(driverWords('winusb')).toMatch(/Ready/);
  expect(driverWords('blocked')).toMatch(/blocked/);
  expect(driverWords('winusb', false)).toMatch(/set it up again/);  // Zadig's or an older Kepyur's WinUSB
  expect(driverWords('winusb', true)).toMatch(/Ready/);
  expect(driverWords('error')).toMatch(/set it up again/);
  expect(driverWords(undefined)).toBe('');
  expect(adapterName({ vendorId: 0x2357, productId: 0x0138 })).toBe('TP-Link Archer T3U Plus (2357:0138)');
  expect(adapterName({ vendorId: 0x0bda, productId: 0xb812 })).toBe('Cudy WU1400 / RTL8812BU (0bda:b812)');
  expect(adapterName({ vendorId: 0x1234, productId: 1 })).toBe('Adapter (1234:0001)');
});
