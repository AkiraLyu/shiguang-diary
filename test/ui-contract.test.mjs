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

test('startup directory selection can create folders on Windows', async () => {
  const [script, html, main] = await Promise.all([
    readFile(join(root, 'public', 'app.js'), 'utf8'),
    readFile(join(root, 'public', 'index.html'), 'utf8'),
    readFile(join(root, 'electron', 'main.mjs'), 'utf8')
  ]);
  assert.match(html, /<h2>选择或创建 Diary 目录<\/h2>/);
  assert.match(html, /id="welcomeChooseButton"[^>]*>选择或创建目录<\/button>/);
  assert.match(main, /properties: \['openDirectory', 'createDirectory', 'promptToCreate'\]/);
  assert.match(main, /await mkdir\(selectedRoot, \{ recursive: true \}\)/);
  assert.match(main, /return \{ canceled: false, created, path: diaryRoot \}/);
  assert.match(script, /if \(result\.created\) showSnackbar\('已创建并打开日记目录'\)/);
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

test('recycle view restores and permanently deletes one or all managed diary files', async () => {
  const [script, html, styles, main, preload, server] = await Promise.all([
    readFile(join(root, 'public', 'app.js'), 'utf8'),
    readFile(join(root, 'public', 'index.html'), 'utf8'),
    readFile(join(root, 'public', 'styles.css'), 'utf8'),
    readFile(join(root, 'electron', 'main.mjs'), 'utf8'),
    readFile(join(root, 'electron', 'preload.cjs'), 'utf8'),
    readFile(join(root, 'server.mjs'), 'utf8')
  ]);
  assert.match(html, /class="year-jump-button trash-button" id="trashButton"/);
  assert.match(html, /class="trash-view hidden" id="trashView"/);
  assert.match(script, /function renderTrash\(\)/);
  assert.match(script, /dataSource\.restoreTrash\(id\)/);
  assert.match(script, /dataSource\.emptyTrash\(\)/);
  assert.match(script, /dataSource\.deleteTrash\(request\.id\)/);
  assert.match(script, /function requestEmptyTrash\(\)/);
  assert.match(script, /function requestDeleteTrashFromView\(id\)/);
  assert.match(script, /data-trash-delete=/);
  assert.doesNotMatch(script, /class="trash-card-icon"/);
  assert.match(script, /restoring \? '正在恢复' : '恢复'/);
  assert.match(html, /id="trashDeleteDialog"/);
  assert.match(html, /将被永久删除，此操作无法撤销/);
  assert.match(script, /日记已移入日记库的 \.Trash/);
  assert.match(styles, /\.trash-grid\s*{/);
  assert.match(main, /moveEntryToTrash\(root, date\)/);
  assert.match(main, /emptyTrashEntries\(root\)/);
  assert.match(main, /deleteTrashEntry\(root, id\)/);
  assert.match(main, /removeTrashLocations\(root, result\.ids\)/);
  assert.match(main, /removeTrashLocations\(root, \[result\.id\]\)/);
  assert.match(preload, /listTrash: \(\) => ipcRenderer\.invoke\('diary:list-trash'\)/);
  assert.match(preload, /restoreTrash: \(id\) => ipcRenderer\.invoke\('diary:restore-trash', id\)/);
  assert.match(preload, /emptyTrash: \(\) => ipcRenderer\.invoke\('diary:empty-trash'\)/);
  assert.match(preload, /deleteTrash: \(id\) => ipcRenderer\.invoke\('diary:delete-trash', id\)/);
  assert.match(server, /url\.pathname === '\/api\/trash' && request\.method === 'DELETE'/);
  assert.match(server, /deleteTrashEntry\(DIARY_ROOT, id\)/);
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
  assert.match(script, /function analysisLocationsHtml\(locations\)/);
  assert.match(script, /data-analysis-location=/);
  assert.match(script, /dataSource\.getAnalysisInsights\(options\)/);
  assert.match(styles, /\.analysis-metrics\s*{/);
  assert.match(styles, /\.analysis-location-layout\s*{/);
  assert.match(main, /ipcMain\.handle\('diary:analysis-insights'/);
  assert.match(preload, /getAnalysisInsights: \(options\) => ipcRenderer\.invoke\('diary:analysis-insights', options\)/);
  assert.match(store, /ANALYSIS_DATABASE_NAME = 'analysis\.sqlite3'/);
  assert.match(store, /stripLeadingFrontmatter/);
  assert.match(store, /function locationInsights\(/);
  assert.match(store, /CREATE TABLE IF NOT EXISTS document_locations/);
  assert.match(store, /extractDiaryLocation\(content\)/);
  assert.match(store, /LOCATION_DATABASE_NAME/);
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

test('background transparency keeps foreground opaque and uses native Windows acrylic', async () => {
  const [script, html, styles, main] = await Promise.all([
    readFile(join(root, 'public', 'app.js'), 'utf8'),
    readFile(join(root, 'public', 'index.html'), 'utf8'),
    readFile(join(root, 'public', 'styles.css'), 'utf8'),
    readFile(join(root, 'electron', 'main.mjs'), 'utf8')
  ]);
  assert.match(html, /<strong>背景透明度<\/strong>[\s\S]*?id="backgroundTransparencyInput"[^>]*min="0" max="100"/);
  assert.match(html, /支持时显示系统背景模糊，文字和图标保持清晰/);
  assert.match(script, /setProperty\('--window-background-opacity', `\$\{100 - transparency\}%`\)/);
  assert.match(script, /dataSource\.updateConfig\(\{ backgroundTransparency \}\)/);
  assert.match(styles, /body\s*{[\s\S]*?background:\s*transparent;/);
  assert.match(styles, /var\(--window-background-opacity\)/);
  assert.doesNotMatch(styles, /\.app-shell\s*{[^}]*\bopacity\s*:/);
  assert.match(main, /transparent:\s*true/);
  assert.match(main, /frame:\s*!isWindows/);
  assert.match(main, /backgroundColor:\s*'#00000000'/);
  assert.match(main, /titleBarStyle:[^\n]*isWindows \? 'hidden'/);
  assert.match(main, /titleBarOverlay: windowControlsOverlayOptions\(\)/);
  assert.match(main, /backgroundMaterial: windowsBackgroundMaterial\(\)/);
  assert.match(main, /setBackgroundMaterial\(windowsBackgroundMaterial\(\)\)/);
  assert.match(styles, /env\(titlebar-area-width, 100vw\)/);
  assert.match(main, /backgroundTransparency: normalizeBackgroundTransparency\(value\.backgroundTransparency\)/);
  assert.doesNotMatch(main, /\.setOpacity\(/);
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

test('desktop restores the last normal window size after reopening maximized', async () => {
  const [main, windowState] = await Promise.all([
    readFile(join(root, 'electron', 'main.mjs'), 'utf8'),
    readFile(join(root, 'electron', 'window-state.mjs'), 'utf8')
  ]);
  assert.match(main, /windowState: normalizeWindowState\(value\.windowState\)/);
  assert.match(main, /width: initialWindowState\.width/);
  assert.match(main, /height: initialWindowState\.height/);
  assert.match(main, /if \(initialWindowState\.maximized\) window\.maximize\(\)/);
  assert.match(main, /window\.on\('resize', scheduleSave\)/);
  assert.match(main, /window\.on\('maximize', scheduleSave\)/);
  assert.match(main, /window\.on\('unmaximize', scheduleSave\)/);
  assert.match(windowState, /window\.getNormalBounds\(\)/);
  assert.match(windowState, /maximized: window\.isMaximized\(\)/);
});

test('compose location search confirms an AMap candidate and stores coordinates outside frontmatter', async () => {
  const [script, html, styles, main, preload, store, service] = await Promise.all([
    readFile(join(root, 'public', 'app.js'), 'utf8'),
    readFile(join(root, 'public', 'index.html'), 'utf8'),
    readFile(join(root, 'public', 'styles.css'), 'utf8'),
    readFile(join(root, 'electron', 'main.mjs'), 'utf8'),
    readFile(join(root, 'electron', 'preload.cjs'), 'utf8'),
    readFile(join(root, 'electron', 'location-store.mjs'), 'utf8'),
    readFile(join(root, 'electron', 'location-service.mjs'), 'utf8')
  ]);
  assert.match(html, /id="composeLocationInput"[\s\S]*?role="combobox"[\s\S]*?aria-controls="composeLocationSuggestions"/);
  assert.match(html, /id="composeLocationSuggestions" role="listbox"/);
  assert.match(html, /<strong>高德地点搜索<\/strong>[\s\S]*?id="amapKeyInput"/);
  assert.match(script, /dataSource\.searchLocations\(query\)/);
  assert.match(script, /state\.draft\.savedLocation = \{ \.\.\.candidate \}/);
  assert.match(script, /dataSource\.writeEntry\(date, content, savedLocation\)/);
  assert.match(script, /data-location-date=/);
  assert.match(styles, /\.location-suggestions\s*{/);
  assert.match(main, /ipcMain\.handle\('diary:location-search'/);
  assert.match(main, /ipcMain\.handle\('diary:location-open'/);
  assert.match(html, /id="passwordStoreSelect"[\s\S]*?<option value="kwallet6">KWallet 6<\/option>/);
  assert.match(main, /appendSwitch\('password-store', startupPasswordStore\)/);
  assert.match(main, /safeStorage\.getSelectedStorageBackend\(\)/);
  assert.match(main, /appConfig\.amapKeyEncrypted = encryptAmapKey\(value\)/);
  assert.match(main, /\['basic_text', 'unknown'\]\.includes\(backend\)/);
  assert.match(preload, /searchLocations: \(query\) => ipcRenderer\.invoke\('diary:location-search', query\)/);
  assert.match(preload, /openEntryLocation: \(date\) => ipcRenderer\.invoke\('diary:location-open', date\)/);
  assert.match(store, /LOCATION_DATABASE_NAME = 'locations\.sqlite3'/);
  assert.match(service, /restapi\.amap\.com\/v3\/assistant\/inputtips/);
  assert.match(service, /uri\.amap\.com\/marker/);
  assert.match(script, /line\('地点', draft\.fields\.地点\)/);
  assert.doesNotMatch(script, /line\('(经度|纬度|坐标|longitude|latitude)'/);
});

test('legacy location migration is SQLite-only, grouped, scoped, backed up, and undoable', async () => {
  const [script, html, styles, main, preload, migration, store] = await Promise.all([
    readFile(join(root, 'public', 'app.js'), 'utf8'),
    readFile(join(root, 'public', 'index.html'), 'utf8'),
    readFile(join(root, 'public', 'styles.css'), 'utf8'),
    readFile(join(root, 'electron', 'main.mjs'), 'utf8'),
    readFile(join(root, 'electron', 'preload.cjs'), 'utf8'),
    readFile(join(root, 'electron', 'location-migration.mjs'), 'utf8'),
    readFile(join(root, 'electron', 'location-store.mjs'), 'utf8')
  ]);
  assert.match(html, /id="locationMigrationDialog"[\s\S]*?不修改任何 Markdown 或 Frontmatter/);
  assert.match(script, /function openLocationMigration\(\)/);
  assert.match(script, /dataSource\.searchLocations\(\{[\s\S]*?cityLimit:/);
  assert.match(script, /scope: locationMigrationScope\(\)/);
  assert.match(script, /dataSource\.undoLocationMigration\(\)/);
  assert.match(styles, /\.location-migration-workspace\s*\{/);
  assert.match(styles, /\.location-migration-summary\s*\{/);
  for (const channel of ['status', 'apply', 'skip', 'reset-skips', 'undo']) {
    assert.match(main, new RegExp(`ipcMain\\.handle\\('diary:location-migration-${channel}'`));
    assert.match(preload, new RegExp(`ipcRenderer\\.invoke\\('diary:location-migration-${channel}'`));
  }
  assert.match(migration, /await store\.backupTo\(backupPath\)/);
  assert.match(migration, /await verifyTargets\(root, entries\)/);
  assert.doesNotMatch(migration, /writeFile/);
  assert.match(store, /CREATE TABLE IF NOT EXISTS migration_runs/);
  assert.match(store, /CREATE TABLE IF NOT EXISTS migration_exclusions/);
  assert.match(store, /DELETE FROM entry_locations WHERE migration_run_id = \?/);
});

test('insight coordinates open in a paged in-app AMap snapshot without exposing the key', async () => {
  const [script, html, styles, main, preload, service] = await Promise.all([
    readFile(join(root, 'public', 'app.js'), 'utf8'),
    readFile(join(root, 'public', 'index.html'), 'utf8'),
    readFile(join(root, 'public', 'styles.css'), 'utf8'),
    readFile(join(root, 'electron', 'main.mjs'), 'utf8'),
    readFile(join(root, 'electron', 'preload.cjs'), 'utf8'),
    readFile(join(root, 'electron', 'location-service.mjs'), 'utf8')
  ]);
  assert.match(html, /id="locationMapDialog"[\s\S]*?<h2>地点地图<\/h2>/);
  assert.doesNotMatch(html, /以 GCJ-02 坐标显示当前统计范围内已确认的地点/);
  assert.match(html, /img-src[^;]*diary-map:/);
  assert.match(script, /LOCATION_MAP_PAGE_SIZE = 10/);
  assert.match(script, /data-location-map-open/);
  assert.match(script, /dataSource\.createLocationMap\(points\)/);
  assert.match(script, /function locationMapPointHtml\(/);
  assert.match(script, /data-location-map-page=/);
  assert.doesNotMatch(script, /每页最多显示 10 个高德标注|不发送日记正文|按现有地点字段与已确认坐标统计/);
  assert.match(styles, /\.location-map-layout\s*\{/);
  assert.match(styles, /\.location-map-marker\s*\{/);
  assert.match(main, /scheme: 'diary-map'/);
  assert.match(main, /protocol\.handle\('diary-map', handleDiaryMapRequest\)/);
  assert.match(main, /ipcMain\.handle\('diary:location-map-create'/);
  assert.match(main, /ipcMain\.handle\('diary:location-map-cancel'/);
  assert.match(main, /authorizedLocationMapPoints\(value\)/);
  assert.match(preload, /createLocationMap: \(points\) => ipcRenderer\.invoke\('diary:location-map-create', points\)/);
  assert.match(preload, /cancelLocationMap: \(\) => ipcRenderer\.invoke\('diary:location-map-cancel'\)/);
  assert.match(service, /restapi\.amap\.com\/v3\/staticmap/);
  assert.match(service, /MAX_STATIC_MAP_POINTS = 10/);
  assert.doesNotMatch(script, /snapshot\.key|createLocationMap\([^)]*key/);
});
