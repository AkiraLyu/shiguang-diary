import test from 'node:test';
import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = dirname(dirname(fileURLToPath(import.meta.url)));

test('every renderer element binding exists in the page', async () => {
  const [script, html] = await Promise.all([
    readFile(join(root, 'public', 'app.js'), 'utf8'),
    readFile(join(root, 'public', 'index.html'), 'utf8')
  ]);
  const ids = [...script.matchAll(/document\.querySelector\('#([\w-]+)'\)/g)].map((match) => match[1]);
  assert.ok(ids.length > 20);
  for (const id of ids) assert.match(html, new RegExp(`id=["']${id}["']`), `missing #${id}`);
});

test('page ids are unique', async () => {
  const html = await readFile(join(root, 'public', 'index.html'), 'utf8');
  const ids = [...html.matchAll(/\sid=["']([^"']+)["']/g)].map((match) => match[1]);
  assert.equal(new Set(ids).size, ids.length);
});

test('navigation and destructive actions keep their compact dialog layout', async () => {
  const html = await readFile(join(root, 'public', 'index.html'), 'utf8');
  const yearButton = html.match(/<button class="year-jump-button"[\s\S]*?<\/button>/)?.[0] || '';
  assert.doesNotMatch(yearButton, /时间导航/);
  assert.match(html, /<div class="delete-title">\s*<div class="delete-icon">[\s\S]*?<\/div>\s*<h2>删除这篇日记？<\/h2>/);
});

test('new entry dialog omits secondary English and Chinese descriptions', async () => {
  const html = await readFile(join(root, 'public', 'index.html'), 'utf8');
  const dialog = html.match(/<dialog class="date-dialog"[\s\S]*?<\/dialog>/)?.[0] || '';
  assert.doesNotMatch(dialog, /NEW ENTRY/);
  assert.doesNotMatch(dialog, /文件会自动放入对应年份目录/);
  assert.match(dialog, /<h2>新建日记<\/h2>/);
});

test('image viewer exposes zoom and previous-next controls', async () => {
  const [script, html] = await Promise.all([
    readFile(join(root, 'public', 'app.js'), 'utf8'),
    readFile(join(root, 'public', 'index.html'), 'utf8')
  ]);
  for (const id of ['imageStage', 'imageZoomText', 'resetImageZoomButton', 'previousImageButton', 'nextImageButton']) {
    assert.match(html, new RegExp(`id=["']${id}["']`));
  }
  assert.match(script, /imageStage\.addEventListener\('wheel'/);
  assert.match(script, /event\.key === 'ArrowLeft'/);
  assert.match(script, /event\.key === 'ArrowRight'/);
});

test('desktop images use a streamed local protocol instead of base64 IPC payloads', async () => {
  const [main, html] = await Promise.all([
    readFile(join(root, 'electron', 'main.mjs'), 'utf8'),
    readFile(join(root, 'public', 'index.html'), 'utf8')
  ]);
  assert.match(main, /protocol\.handle\('diary-image'/);
  assert.match(main, /net\.fetch\(pathToFileURL\(target\)\.href\)/);
  assert.doesNotMatch(main, /toString\(['"]base64['"]\)/);
  assert.match(html, /img-src[^;]*diary-image:/);
});

test('desktop applies persisted zoom before and after the first navigation', async () => {
  const main = await readFile(join(root, 'electron', 'main.mjs'), 'utf8');
  assert.match(main, /zoomFactor: configuredZoomFactor/);
  assert.match(main, /webContents\.on\('did-finish-load', applyConfiguredZoom\)/);
  assert.match(main, /once\('ready-to-show',[\s\S]*applyConfiguredZoom\(\)/);
});
