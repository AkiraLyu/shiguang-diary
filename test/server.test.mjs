import test from 'node:test';
import assert from 'node:assert/strict';
import { diaryImagePath, entryPath, isValidDate, safeStaticPath } from '../server.mjs';

test('validates real calendar dates and rejects malformed values', () => {
  assert.equal(isValidDate('2024-02-29'), true);
  assert.equal(isValidDate('2023-02-29'), false);
  assert.equal(isValidDate('2026-13-01'), false);
  assert.equal(isValidDate('../2026-01-01'), false);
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
