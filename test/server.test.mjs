import test from 'node:test';
import assert from 'node:assert/strict';
import { diaryImagePath, entryPath, isAllowedHostHeader, isAllowedOrigin, isValidDate, safeStaticPath } from '../server.mjs';

test('validates real calendar dates and rejects malformed values', () => {
  assert.equal(isValidDate('2024-02-29'), true);
  assert.equal(isValidDate('2023-02-29'), false);
  assert.equal(isValidDate('2026-13-01'), false);
  assert.equal(isValidDate('../2026-01-01'), false);
});

test('only accepts loopback host headers to block DNS rebinding', () => {
  assert.equal(isAllowedHostHeader('127.0.0.1:4173'), true);
  assert.equal(isAllowedHostHeader('localhost:4173'), true);
  assert.equal(isAllowedHostHeader('[::1]:4173'), true);
  assert.equal(isAllowedHostHeader('evil.example.com:4173'), false);
  assert.equal(isAllowedHostHeader('evil.example.com'), false);
  assert.equal(isAllowedHostHeader('127.0.0.1.evil.example.com:4173'), false);
  assert.equal(isAllowedHostHeader(''), false);
  assert.equal(isAllowedHostHeader(undefined), false);
});

test('rejects cross-site origins while allowing non-browser clients', () => {
  assert.equal(isAllowedOrigin(undefined), true);
  assert.equal(isAllowedOrigin('http://127.0.0.1:4173'), true);
  assert.equal(isAllowedOrigin('http://localhost:4173'), true);
  assert.equal(isAllowedOrigin('http://evil.example.com'), false);
  assert.equal(isAllowedOrigin('https://127.0.0.1:4173'), false);
  assert.equal(isAllowedOrigin('null'), false);
  assert.equal(isAllowedOrigin(''), false);
});

test('maps an entry to its fixed two-level Diary path', () => {
  assert.match(entryPath('2026-08-04'), /Diary\/2026\/2026-08-04\.md$/);
  assert.equal(entryPath('not-a-date'), null);
});

test('keeps static file access inside the public directory', () => {
  assert.match(safeStaticPath('/app.js'), /public\/app\.js$/);
  assert.equal(safeStaticPath('/../../server.mjs'), null);
});

test('keeps diary images inside the selected diary tree', () => {
  assert.match(diaryImagePath('2026-08-04', './images/photo.webp').target, /Diary\/2026\/images\/photo\.webp$/);
  assert.match(diaryImagePath('2026-08-04', '../0.media/2026-08-04/photo.webp').target, /Diary\/0\.media\/2026-08-04\/photo\.webp$/);
  assert.equal(diaryImagePath('2026-08-04', '../../outside.png'), null);
  assert.equal(diaryImagePath('2026-08-04', './unsafe.svg'), null);
  assert.equal(diaryImagePath('2026-08-04', 'https://example.com/photo.png'), null);
});
