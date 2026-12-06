import { test, expect } from 'vitest';
import { osOf } from './platform.js';

test('userAgentData platform first', () => {
  expect(osOf({ userAgentData: { platform: 'Windows' }, platform: '', userAgent: '' })).toBe('windows');
  expect(osOf({ userAgentData: { platform: 'Linux' }, platform: 'Linux x86_64', userAgent: '' })).toBe('linux');
  expect(osOf({ userAgentData: { platform: 'macOS' } })).toBe('mac');
});

test('falls back to platform and the user agent', () => {
  expect(osOf({ platform: 'Win32', userAgent: 'Mozilla/5.0 (Windows NT 10.0; Win64; x64)' })).toBe('windows');
  expect(osOf({ platform: 'Linux x86_64', userAgent: 'Mozilla/5.0 (X11; Linux x86_64)' })).toBe('linux');
  expect(osOf({ platform: 'MacIntel', userAgent: 'Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7)' })).toBe('mac');
});

test('Android and ChromeOS are not Linux here', () => {
  expect(osOf({ platform: 'Linux armv81', userAgent: 'Mozilla/5.0 (Linux; Android 14; Pixel 8)' })).toBe('android');
  expect(osOf({ platform: 'Linux x86_64', userAgent: 'Mozilla/5.0 (X11; CrOS x86_64 14541.0.0)' })).toBe('chromeos');
});

test('nothing known', () => {
  expect(osOf({})).toBe('other');
  expect(osOf(undefined)).toBe('other');
});
