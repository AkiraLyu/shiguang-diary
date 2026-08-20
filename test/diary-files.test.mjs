import assert from 'node:assert/strict';
import { mkdtemp, readdir, readFile, rm, writeFile } from 'node:fs/promises';
import { dirname, join } from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import {
  SearchTextCache,
  diaryEntryPath,
  extractDiaryImages,
  isValidDiaryDate,
  listDiaryDates,
  mapWithConcurrency,
  resolveDiaryImagePath,
  writeFileAtomically
} from '../electron/diary-files.mjs';

const ROOT = dirname(dirname(fileURLToPath(import.meta.url)));

test('shared diary rules validate dates and list only fixed year/date paths', async () => {
  const temporary = await mkdtemp(join(ROOT, '.diary-files-test-'));
  const diaryRoot = join(temporary, 'Diary');
  try {
    assert.equal(isValidDiaryDate('2024-02-29'), true);
    assert.equal(isValidDiaryDate('2023-02-29'), false);
    assert.deepEqual(await listDiaryDates(diaryRoot), []);

    await writeFileAtomically(diaryEntryPath(diaryRoot, '2026-08-04'), 'first');
    await writeFileAtomically(diaryEntryPath(diaryRoot, '2025-12-31'), 'second');
    await writeFile(join(diaryRoot, '2026', 'not-a-date.md'), 'ignored');
    assert.deepEqual(await listDiaryDates(diaryRoot), ['2025-12-31', '2026-08-04']);
    assert.deepEqual(
      await listDiaryDates(diaryRoot, { descending: true }),
      ['2026-08-04', '2025-12-31']
    );

    await writeFileAtomically(diaryEntryPath(diaryRoot, '2026-08-04'), 'replaced');
    assert.equal(await readFile(diaryEntryPath(diaryRoot, '2026-08-04'), 'utf8'), 'replaced');
    assert.equal((await readdir(join(diaryRoot, '2026'))).some((name) => name.endsWith('.tmp')), false);
  } finally {
    await rm(temporary, { recursive: true, force: true });
  }
});

test('shared image parsing and path confinement use one supported-format policy', () => {
  const diaryRoot = join(ROOT, 'Diary');
  assert.deepEqual(extractDiaryImages('![封面](<../0.media/2026-08-04/photo.webp> "图")'), [
    { alt: '封面', source: '../0.media/2026-08-04/photo.webp' }
  ]);
  assert.match(
    resolveDiaryImagePath(diaryRoot, '2026-08-04', '../0.media/2026-08-04/photo.webp').target,
    /0\.media[\\/]2026-08-04[\\/]photo\.webp$/
  );
  assert.equal(resolveDiaryImagePath(diaryRoot, '2026-08-04', '../../outside.png'), null);
  assert.equal(resolveDiaryImagePath(diaryRoot, '2026-08-04', './vector.svg'), null);
  assert.equal(resolveDiaryImagePath(diaryRoot, '2026-08-04', 'C:\\outside.png'), null);
});

test('bounded concurrency preserves order and the LRU cache evicts stale text', async () => {
  const values = await mapWithConcurrency([3, 1, 2], 2, async (value) => value * 2);
  assert.deepEqual(values, [6, 2, 4]);

  const cache = new SearchTextCache(10);
  cache.set('a', '12345');
  cache.set('b', '67890');
  assert.equal(cache.get('a'), '12345');
  cache.set('c', 'xx');
  assert.equal(cache.get('b'), null);
  assert.equal(cache.get('a'), '12345');
  assert.equal(cache.byteSize, 7);
  cache.prune(['c']);
  assert.equal(cache.get('a'), null);
  assert.equal(cache.get('c'), 'xx');
});
