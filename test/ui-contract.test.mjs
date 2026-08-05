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
  const [html, styles] = await Promise.all([
    readFile(join(root, 'public', 'index.html'), 'utf8'),
    readFile(join(root, 'public', 'styles.css'), 'utf8')
  ]);
  const yearButton = html.match(/<button class="year-jump-button"[\s\S]*?<\/button>/)?.[0] || '';
  assert.doesNotMatch(yearButton, /时间导航/);
  assert.match(html, /<div class="delete-title">\s*<div class="delete-icon">[\s\S]*?<\/div>\s*<h2>删除这篇日记？<\/h2>/);
  assert.match(styles, /\.delete-dialog \.dialog-actions\s*{\s*justify-content:\s*flex-end;/);
});

test('new entry dialog omits secondary English and Chinese descriptions', async () => {
  const html = await readFile(join(root, 'public', 'index.html'), 'utf8');
  const dialog = html.match(/<dialog class="date-dialog"[\s\S]*?<\/dialog>/)?.[0] || '';
  assert.doesNotMatch(dialog, /NEW ENTRY/);
  assert.doesNotMatch(dialog, /文件会自动放入对应年份目录/);
  assert.match(dialog, /<h2>新建日记<\/h2>/);
});

test('new entries open the centered compose editor instead of editing a timeline bubble', async () => {
  const [script, html, styles] = await Promise.all([
    readFile(join(root, 'public', 'app.js'), 'utf8'),
    readFile(join(root, 'public', 'index.html'), 'utf8'),
    readFile(join(root, 'public', 'styles.css'), 'utf8')
  ]);
  const createEntry = script.match(/async function createEntry\(date\)[\s\S]*?\n}\n\nfunction requestDeleteEntry/)?.[0] || '';
  const newEntryFlow = createEntry.slice(createEntry.indexOf('const template'));
  assert.match(html, /<dialog class="compose-dialog" id="composeDialog">/);
  assert.match(newEntryFlow, /await openComposeEditor\(date\)/);
  assert.doesNotMatch(newEntryFlow, /await startEditing\(date\)/);
  assert.match(styles, /\.compose-dialog\s*{[\s\S]*?width:\s*min\(780px/);
});

test('compose editor provides accessible Markdown insertion tools', async () => {
  const [script, html] = await Promise.all([
    readFile(join(root, 'public', 'app.js'), 'utf8'),
    readFile(join(root, 'public', 'index.html'), 'utf8')
  ]);
  const actions = [...html.matchAll(/data-markdown="([\w-]+)"/g)].map((match) => match[1]);
  assert.deepEqual(actions, [
    'heading', 'bold', 'italic', 'strike', 'code', 'link',
    'bullet', 'numbered', 'quote', 'code-block', 'math', 'image'
  ]);
  assert.match(html, /id="composeToolbar" role="toolbar" aria-label="Markdown 快捷插入"/);
  assert.match(script, /composeToolbar\.addEventListener\('click'/);
  assert.match(script, /function applyMarkdownTool\(action\)/);
});

test('compose image import uses the desktop portal and inserts a dated media link', async () => {
  const [script, html, main, preload] = await Promise.all([
    readFile(join(root, 'public', 'app.js'), 'utf8'),
    readFile(join(root, 'public', 'index.html'), 'utf8'),
    readFile(join(root, 'electron', 'main.mjs'), 'utf8'),
    readFile(join(root, 'electron', 'preload.cjs'), 'utf8')
  ]);
  assert.match(html, /id="importImageButton"[^>]*aria-label="从文件导入图片"/);
  assert.match(script, /dataSource\.importImage\(date\)/);
  assert.match(script, /const markdown = `!\[\$\{alt\}]\(<\$\{result\.path\}>\)`/);
  assert.match(main, /appendSwitch\('xdg-portal-required'\)/);
  assert.match(main, /ipcMain\.handle\('diary:import-image'/);
  assert.match(main, /properties: \['openFile'\]/);
  assert.match(preload, /importImage: \(date\) => ipcRenderer\.invoke\('diary:import-image', date\)/);
});

test('gallery view uses the timeline and the existing image viewer', async () => {
  const [script, html, main, preload] = await Promise.all([
    readFile(join(root, 'public', 'app.js'), 'utf8'),
    readFile(join(root, 'public', 'index.html'), 'utf8'),
    readFile(join(root, 'electron', 'main.mjs'), 'utf8'),
    readFile(join(root, 'electron', 'preload.cjs'), 'utf8')
  ]);
  assert.match(html, /class="year-jump-button gallery-button" id="galleryButton"/);
  assert.match(script, /function galleryArticleHtml\(entry\)/);
  assert.match(script, /class="timeline-entry gallery-entry"/);
  assert.match(script, /data-action="image"/);
  assert.match(script, /if \(state\.activeView === 'gallery'\) return galleryArticleHtml\(entry\)/);
  assert.match(preload, /listImages: \(\) => ipcRenderer\.invoke\('diary:list-images'\)/);
  assert.match(main, /ipcMain\.handle\('diary:list-images'/);
});

test('calendar heatmap creates blank dates and opens recorded dates on the timeline', async () => {
  const [script, html, styles] = await Promise.all([
    readFile(join(root, 'public', 'app.js'), 'utf8'),
    readFile(join(root, 'public', 'index.html'), 'utf8'),
    readFile(join(root, 'public', 'styles.css'), 'utf8')
  ]);
  assert.match(html, /class="year-jump-button calendar-button" id="calendarButton"/);
  assert.match(html, /class="calendar-view hidden" id="calendarView"/);
  assert.match(script, /function renderCalendar\(/);
  assert.match(script, /buildCalendarYear\(state\.calendarYear, recordedDates\)/);
  assert.match(script, /if \(entryForDate\(date\)\) \{\s*void openTimelineDate\(date\)/);
  assert.match(script, /day\.disabled = true;\s*void createEntry\(date\)/);
  assert.match(styles, /\.calendar-months\s*{[\s\S]*?grid-template-columns:\s*repeat\(2/);
  assert.match(styles, /\.calendar-day\.recorded\s*{/);
});

test('wander view provides looping stacked cards for random and whole-month memories', async () => {
  const [script, html, styles] = await Promise.all([
    readFile(join(root, 'public', 'app.js'), 'utf8'),
    readFile(join(root, 'public', 'index.html'), 'utf8'),
    readFile(join(root, 'public', 'styles.css'), 'utf8')
  ]);
  assert.match(html, /class="year-jump-button wander-button" id="wanderButton"/);
  assert.match(html, /class="wander-view hidden" id="wanderView"/);
  assert.match(script, /entriesAtWholeMonthIntervals\(state\.entries, referenceDay\)/);
  assert.match(script, /wanderSectionHtml\('random'\)/);
  assert.match(script, /wanderSectionHtml\('today'\)/);
  assert.match(script, /wrappedIndex\(state\.wanderIndices\[name\] \+ direction, entries\.length\)/);
  assert.match(script, /deck\.classList\.remove\('is-sliding-next', 'is-sliding-previous'\)/);
  assert.match(script, /!state\.wanderAnimating\.has\(name\)/);
  assert.match(script, /pointerdown/);
  assert.match(script, /event\.target\.closest\('button, a, input, textarea, select'\)/);
  assert.match(script, /setActiveView\('diary', \{ targetMonth: date\.slice\(0, 7\) \}\)/);
  assert.match(script, /loadEntryContent\(date, \{ priority: true \}\)/);
  assert.match(script, /timelineFocusObserver = new ResizeObserver\(scheduleTimelineEntryCenter\)/);
  assert.match(script, /card\.top \+ card\.height \/ 2 - \(viewport\.top \+ viewport\.height \/ 2\)/);
  const openFlow = script.match(/async function openTimelineDate\(date\)[\s\S]*?\n}/)?.[0] || '';
  assert.doesNotMatch(openFlow, /scrollIntoView/);
  assert.match(styles, /\.wander-card\.is-next\s*{/);
  assert.match(styles, /\.wander-deck\.is-sliding-next \.wander-card\.is-current\s*{/);
});

test('recycle view lists and restores diaries stored in the library .Trash', async () => {
  const [script, html, styles, main, preload] = await Promise.all([
    readFile(join(root, 'public', 'app.js'), 'utf8'),
    readFile(join(root, 'public', 'index.html'), 'utf8'),
    readFile(join(root, 'public', 'styles.css'), 'utf8'),
    readFile(join(root, 'electron', 'main.mjs'), 'utf8'),
    readFile(join(root, 'electron', 'preload.cjs'), 'utf8')
  ]);
  assert.match(html, /class="year-jump-button trash-button" id="trashButton"/);
  assert.match(html, /class="trash-view hidden" id="trashView"/);
  assert.match(script, /function renderTrash\(\)/);
  assert.match(script, /dataSource\.restoreTrash\(id\)/);
  assert.match(script, /日记已移入日记库的 \.Trash/);
  assert.match(styles, /\.trash-grid\s*{/);
  assert.match(main, /moveEntryToTrash\(root, date\)/);
  assert.match(preload, /listTrash: \(\) => ipcRenderer\.invoke\('diary:list-trash'\)/);
  assert.match(preload, /restoreTrash: \(id\) => ipcRenderer\.invoke\('diary:restore-trash', id\)/);
});

test('insights view uses the local SQLite analysis service without changing diary frontmatter', async () => {
  const [html, script, styles, main, preload, store] = await Promise.all([
    readFile(join(root, 'public', 'index.html'), 'utf8'),
    readFile(join(root, 'public', 'app.js'), 'utf8'),
    readFile(join(root, 'public', 'styles.css'), 'utf8'),
    readFile(join(root, 'electron', 'main.mjs'), 'utf8'),
    readFile(join(root, 'electron', 'preload.cjs'), 'utf8'),
    readFile(join(root, 'electron', 'analysis-store.mjs'), 'utf8')
  ]);
  assert.match(html, /class="year-jump-button analysis-button" id="analysisButton"/);
  assert.match(html, /class="analysis-view hidden" id="analysisView"/);
  assert.match(script, /function renderAnalysis\(\)/);
  assert.match(script, /dataSource\.getAnalysisInsights\(options\)/);
  assert.match(styles, /\.analysis-metrics\s*{/);
  assert.match(main, /ipcMain\.handle\('diary:analysis-insights'/);
  assert.match(preload, /getAnalysisInsights: \(options\) => ipcRenderer\.invoke\('diary:analysis-insights', options\)/);
  assert.match(store, /ANALYSIS_DATABASE_NAME = 'analysis\.sqlite3'/);
  assert.match(store, /stripLeadingFrontmatter/);
  assert.doesNotMatch(store, /writeFile\(/);
});

test('dark mode is visually configurable and persisted with desktop settings', async () => {
  const [script, html, styles, main] = await Promise.all([
    readFile(join(root, 'public', 'app.js'), 'utf8'),
    readFile(join(root, 'public', 'index.html'), 'utf8'),
    readFile(join(root, 'public', 'styles.css'), 'utf8'),
    readFile(join(root, 'electron', 'main.mjs'), 'utf8')
  ]);
  assert.match(html, /<strong>深色模式<\/strong>[\s\S]*?id="darkModeToggle"/);
  assert.match(script, /document\.documentElement\.dataset\.theme = state\.darkMode \? 'dark' : 'light'/);
  assert.match(script, /dataSource\.updateConfig\(\{ darkMode: state\.darkMode \}\)/);
  assert.match(styles, /:root\[data-theme='dark'\]\s*{/);
  assert.match(main, /darkMode: typeof value\.darkMode === 'boolean'/);
  assert.match(main, /nativeTheme\.themeSource = appConfig\.darkMode \? 'dark' : 'light'/);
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
