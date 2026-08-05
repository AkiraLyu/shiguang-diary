import { app, BrowserWindow, dialog, ipcMain, nativeTheme, net, protocol, shell } from 'electron';
import { readFile, readdir, mkdir, rename, stat, writeFile } from 'node:fs/promises';
import { dirname, extname, join, resolve, sep } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { AnalysisService } from './analysis-service.mjs';
import { copyImageIntoDiary, IMPORTABLE_IMAGE_EXTENSIONS } from './media-import.mjs';
import { listTrashEntries, moveEntryToTrash, restoreTrashEntry } from './trash-store.mjs';

if (process.platform === 'linux') app.commandLine.appendSwitch('xdg-portal-required');
protocol.registerSchemesAsPrivileged([{
  scheme: 'diary-image',
  privileges: { standard: true, secure: true, stream: true }
}]);

const APP_ROOT = dirname(dirname(fileURLToPath(import.meta.url)));
const DATE_PATTERN = /^(\d{4})-(\d{2})-(\d{2})$/;
const YEAR_PATTERN = /^\d{4}$/;
const MAX_CONTENT_SIZE = 2 * 1024 * 1024;
const MAX_IMAGE_SIZE = 12 * 1024 * 1024;
const MAX_SEARCH_CACHE_SIZE = 64 * 1024 * 1024;
const IMAGE_TYPES = new Map([
  ['.png', 'image/png'],
  ['.jpg', 'image/jpeg'],
  ['.jpeg', 'image/jpeg'],
  ['.gif', 'image/gif'],
  ['.webp', 'image/webp'],
  ['.avif', 'image/avif']
]);
const DEFAULT_CONFIG = Object.freeze({ diaryRoot: null, zoom: 110, showNavigator: false, darkMode: false });

let diaryRoot = null;
let appConfig = { ...DEFAULT_CONFIG };
let configWriteChain = Promise.resolve();
const searchTextCache = new Map();
const searchTextRequests = new Map();
let searchTextCacheSize = 0;
let diaryGeneration = 0;
let trashMutationChain = Promise.resolve();
let analysisService = null;

function broadcastAnalysisProgress(progress) {
  for (const window of BrowserWindow.getAllWindows()) {
    if (!window.isDestroyed()) window.webContents.send('diary:analysis-progress', progress);
  }
}

async function replaceAnalysisService(root) {
  const previous = analysisService;
  analysisService = root ? new AnalysisService(root, { onProgress: broadcastAnalysisProgress }) : null;
  if (previous) await previous.close();
}

function requireAnalysisService() {
  const root = requireRoot();
  if (!analysisService) analysisService = new AnalysisService(root, { onProgress: broadcastAnalysisProgress });
  return analysisService;
}

function analysisOptions(value = {}) {
  return {
    startDate: typeof value?.startDate === 'string' ? value.startDate : '',
    endDate: typeof value?.endDate === 'string' ? value.endDate : '',
    termLimit: Number(value?.termLimit) || 40
  };
}

function refreshAnalysisDate(date) {
  if (!analysisService) return;
  void analysisService.indexDate(date).catch((error) => console.error('Failed to update analysis index:', error));
}

function removeAnalysisDate(date) {
  if (!analysisService) return;
  void analysisService.removeDate(date).catch((error) => console.error('Failed to update analysis index:', error));
}

function queueTrashMutation(task) {
  const request = trashMutationChain.catch(() => undefined).then(task);
  trashMutationChain = request.catch(() => undefined);
  return request;
}

function cachedSearchText(date) {
  const cached = searchTextCache.get(date);
  if (!cached) return null;
  searchTextCache.delete(date);
  searchTextCache.set(date, cached);
  return cached.text;
}

function cacheSearchText(date, text) {
  const existing = searchTextCache.get(date);
  if (existing) searchTextCacheSize -= existing.size;
  searchTextCache.delete(date);
  const size = Buffer.byteLength(text, 'utf8');
  if (size > MAX_SEARCH_CACHE_SIZE) return;
  while (searchTextCacheSize + size > MAX_SEARCH_CACHE_SIZE && searchTextCache.size) {
    const oldestDate = searchTextCache.keys().next().value;
    const oldest = searchTextCache.get(oldestDate);
    searchTextCache.delete(oldestDate);
    searchTextCacheSize -= oldest.size;
  }
  searchTextCache.set(date, { text, size });
  searchTextCacheSize += size;
}

function deleteCachedSearchText(date) {
  const cached = searchTextCache.get(date);
  if (cached) searchTextCacheSize -= cached.size;
  searchTextCache.delete(date);
}

function resetSearchCache() {
  diaryGeneration += 1;
  searchTextCache.clear();
  searchTextRequests.clear();
  searchTextCacheSize = 0;
}

function configPath() {
  return join(app.getPath('userData'), 'config.json');
}

function normalizeConfig(value = {}) {
  const zoom = Number(value.zoom);
  return {
    diaryRoot: typeof value.diaryRoot === 'string' && value.diaryRoot ? value.diaryRoot : null,
    zoom: Number.isFinite(zoom) ? Math.min(150, Math.max(80, Math.round(zoom / 5) * 5)) : 110,
    showNavigator: typeof value.showNavigator === 'boolean' ? value.showNavigator : false,
    darkMode: typeof value.darkMode === 'boolean' ? value.darkMode : false
  };
}

async function loadConfig() {
  try {
    appConfig = normalizeConfig(JSON.parse(await readFile(configPath(), 'utf8')));
  } catch (error) {
    if (error.code !== 'ENOENT') console.error('Failed to read config:', error);
    appConfig = { ...DEFAULT_CONFIG };
  }
  diaryRoot = appConfig.diaryRoot;
}

function saveConfig() {
  const snapshot = `${JSON.stringify(appConfig, null, 2)}\n`;
  configWriteChain = configWriteChain.catch(() => undefined).then(async () => {
    const target = configPath();
    const temporary = `${target}.${process.pid}.tmp`;
    await mkdir(dirname(target), { recursive: true });
    await writeFile(temporary, snapshot, 'utf8');
    await rename(temporary, target);
  });
  return configWriteChain;
}

function isValidDate(date) {
  const match = DATE_PATTERN.exec(date);
  if (!match) return false;
  const [, year, month, day] = match;
  const parsed = new Date(`${date}T00:00:00Z`);
  return (
    !Number.isNaN(parsed.getTime()) &&
    parsed.getUTCFullYear() === Number(year) &&
    parsed.getUTCMonth() + 1 === Number(month) &&
    parsed.getUTCDate() === Number(day)
  );
}

function requireRoot() {
  if (!diaryRoot) throw new Error('请先选择日记目录');
  return diaryRoot;
}

function entryPath(date) {
  if (!isValidDate(date)) throw new Error('日期无效');
  return join(requireRoot(), date.slice(0, 4), `${date}.md`);
}

function imagePath(date, source) {
  if (typeof source !== 'string' || !source || /^[a-z]+:/i.test(source)) throw new Error('图片路径无效');
  const root = resolve(requireRoot());
  const relative = decodeURIComponent(source.split('#')[0].split('?')[0]);
  const target = resolve(dirname(entryPath(date)), relative);
  if (target !== root && !target.startsWith(`${root}${sep}`)) throw new Error('图片必须位于日记目录内');
  const mimeType = IMAGE_TYPES.get(extname(target).toLowerCase());
  if (!mimeType) throw new Error('不支持此图片格式');
  return { target, mimeType };
}

async function handleDiaryImageRequest(request) {
  try {
    const url = new URL(request.url);
    if (url.hostname !== 'local' || Number(url.searchParams.get('generation')) !== diaryGeneration) {
      return new Response('', { status: 410 });
    }
    const date = decodeURIComponent(url.pathname.slice(1));
    const source = url.searchParams.get('source') || '';
    const { target, mimeType } = imagePath(date, source);
    const details = await stat(target);
    if (!details.isFile() || details.size > MAX_IMAGE_SIZE) return new Response('', { status: 413 });
    const response = await net.fetch(pathToFileURL(target).href);
    const headers = new Headers(response.headers);
    headers.set('Content-Type', mimeType);
    headers.set('Content-Length', String(details.size));
    headers.set('Cache-Control', 'private, max-age=300');
    return new Response(response.body, { status: response.status, headers });
  } catch {
    return new Response('', { status: 404 });
  }
}

function parseEntry(date, content) {
  const normalized = content.replace(/\r\n/g, '\n');
  const fields = { 时间: '', 天气: '', 地点: '' };
  let body = normalized;
  if (normalized.startsWith('---\n')) {
    const closing = normalized.indexOf('\n---', 4);
    if (closing !== -1) {
      for (const line of normalized.slice(4, closing).split('\n')) {
        const colon = line.indexOf(':');
        if (colon === -1) continue;
        const key = line.slice(0, colon).trim();
        if (Object.hasOwn(fields, key)) fields[key] = line.slice(colon + 1).trim();
      }
      body = normalized.slice(closing + 4).replace(/^\n+/, '');
    }
  }
  const excerpt = body
    .replace(/```[\s\S]*?```/g, ' ')
    .replace(/[#>*_`\[\]()!-]/g, ' ')
    .replace(/\s+/g, ' ')
    .trim()
    .slice(0, 120);
  return { date, content: normalized, fields, excerpt };
}

function extractDiaryImages(content) {
  const pattern = /!\[([^\]]*)\]\((?:<([^>]+)>|([^\s)]+))(?:\s+["'][^"']*["'])?\)/g;
  return [...String(content || '').matchAll(pattern)].map((match) => ({
    alt: match[1] || '日记图片',
    source: match[2] || match[3]
  }));
}

async function listDates() {
  const root = requireRoot();
  await mkdir(root, { recursive: true });
  const years = await readdir(root, { withFileTypes: true });
  const entries = await Promise.all(
    years
      .filter((item) => item.isDirectory() && YEAR_PATTERN.test(item.name))
      .map(async (year) => {
        const files = await readdir(join(root, year.name), { withFileTypes: true });
        return files
          .filter((file) => file.isFile() && file.name.endsWith('.md'))
          .map((file) => file.name.slice(0, -3))
          .filter((date) => date.startsWith(`${year.name}-`) && isValidDate(date));
      })
  );
  return entries.flat().sort((a, b) => b.localeCompare(a));
}

async function listEntries() {
  const dates = await listDates();
  const available = new Set(dates);
  for (const date of searchTextCache.keys()) {
    if (!available.has(date)) deleteCachedSearchText(date);
  }
  return dates.map((date) => ({ date }));
}

async function listImageEntries() {
  const dates = await listDates();
  const entries = await mapWithConcurrency(dates, 12, async (date) => {
    try {
      const images = extractDiaryImages(await readFile(entryPath(date), 'utf8'));
      return images.length ? { date, images } : null;
    } catch (error) {
      if (error.code === 'ENOENT') return null;
      throw error;
    }
  });
  return entries.filter(Boolean);
}

async function mapWithConcurrency(items, limit, mapper) {
  const results = new Array(items.length);
  let cursor = 0;
  async function worker() {
    while (cursor < items.length) {
      const index = cursor;
      cursor += 1;
      results[index] = await mapper(items[index], index);
    }
  }
  const workerCount = Math.min(items.length, Math.max(1, limit));
  await Promise.all(Array.from({ length: workerCount }, () => worker()));
  return results;
}

async function searchableEntry(date) {
  const cached = cachedSearchText(date);
  if (cached) return cached;
  const generation = diaryGeneration;
  const requestKey = `${generation}\u0000${date}`;
  if (!searchTextRequests.has(requestKey)) {
    const target = entryPath(date);
    const request = (async () => {
      try {
        const content = await readFile(target, 'utf8');
        const searchable = `${date}\n${content}`.toLocaleLowerCase('zh-CN');
        if (generation === diaryGeneration) cacheSearchText(date, searchable);
        return searchable;
      } catch (error) {
        if (error.code === 'ENOENT') return null;
        throw error;
      } finally {
        searchTextRequests.delete(requestKey);
      }
    })();
    searchTextRequests.set(requestKey, request);
  }
  return searchTextRequests.get(requestKey);
}

function createWindow() {
  const configuredZoomFactor = appConfig.zoom / 100;
  const window = new BrowserWindow({
    width: 1180,
    height: 780,
    minWidth: 720,
    minHeight: 560,
    backgroundColor: appConfig.darkMode ? '#141217' : '#f8f7fb',
    titleBarStyle: 'hiddenInset',
    autoHideMenuBar: true,
    show: false,
    webPreferences: {
      preload: join(APP_ROOT, 'electron', 'preload.cjs'),
      contextIsolation: true,
      nodeIntegration: false,
      sandbox: true,
      zoomFactor: configuredZoomFactor
    }
  });

  const applyConfiguredZoom = () => window.webContents.setZoomFactor(appConfig.zoom / 100);
  window.webContents.on('did-finish-load', applyConfiguredZoom);
  window.once('ready-to-show', () => {
    applyConfiguredZoom();
    window.show();
  });
  window.loadFile(join(APP_ROOT, 'public', 'index.html'));
  window.webContents.setWindowOpenHandler(({ url }) => {
    if (/^https?:\/\//.test(url)) void shell.openExternal(url);
    return { action: 'deny' };
  });
}

ipcMain.handle('diary:choose-directory', async () => {
  const result = await dialog.showOpenDialog({
    title: '选择 Diary 日记目录',
    buttonLabel: '选择此目录',
    properties: ['openDirectory', 'createDirectory']
  });
  if (result.canceled || !result.filePaths[0]) return { canceled: true };
  diaryRoot = result.filePaths[0];
  resetSearchCache();
  await replaceAnalysisService(diaryRoot);
  appConfig.diaryRoot = diaryRoot;
  await saveConfig();
  return { canceled: false, path: diaryRoot };
});

ipcMain.handle('diary:get-status', () => ({ selected: Boolean(diaryRoot), path: diaryRoot }));

ipcMain.handle('diary:get-config', () => ({
  directoryPath: diaryRoot,
  zoom: appConfig.zoom,
  showNavigator: appConfig.showNavigator,
  darkMode: appConfig.darkMode
}));

ipcMain.handle('diary:update-config', async (event, patch) => {
  if (patch && Object.hasOwn(patch, 'zoom')) {
    const zoom = Number(patch.zoom);
    if (!Number.isFinite(zoom)) throw new Error('缩放比例无效');
    appConfig.zoom = Math.min(150, Math.max(80, Math.round(zoom / 5) * 5));
    BrowserWindow.fromWebContents(event.sender)?.webContents.setZoomFactor(appConfig.zoom / 100);
  }
  if (patch && Object.hasOwn(patch, 'showNavigator')) {
    appConfig.showNavigator = Boolean(patch.showNavigator);
  }
  if (patch && Object.hasOwn(patch, 'darkMode')) {
    appConfig.darkMode = Boolean(patch.darkMode);
    nativeTheme.themeSource = appConfig.darkMode ? 'dark' : 'light';
  }
  await saveConfig();
  return { zoom: appConfig.zoom, showNavigator: appConfig.showNavigator, darkMode: appConfig.darkMode };
});

ipcMain.handle('diary:list', async () => ({ path: requireRoot(), entries: await listEntries() }));

ipcMain.handle('diary:list-images', async () => listImageEntries());

ipcMain.handle('diary:list-trash', async () => listTrashEntries(requireRoot()));

ipcMain.handle('diary:analysis-insights', async (_event, options) => (
  requireAnalysisService().insights(analysisOptions(options))
));

ipcMain.handle('diary:analysis-reindex', async (_event, options) => (
  requireAnalysisService().reindex(analysisOptions(options))
));

ipcMain.handle('diary:import-image', async (event, date) => {
  if (!isValidDate(date)) throw new Error('日期无效');
  const owner = BrowserWindow.fromWebContents(event.sender);
  const result = await dialog.showOpenDialog(owner, {
    title: '选择要插入的图片',
    buttonLabel: '复制并插入',
    properties: ['openFile'],
    filters: [{ name: '图片', extensions: [...IMPORTABLE_IMAGE_EXTENSIONS] }]
  });
  if (result.canceled || !result.filePaths[0]) return { canceled: true };
  const imported = await copyImageIntoDiary({
    diaryRoot: requireRoot(),
    date,
    sourcePath: result.filePaths[0],
    maxSize: MAX_IMAGE_SIZE
  });
  return { canceled: false, ...imported };
});

ipcMain.handle('diary:read', async (_event, date) => {
  const content = await readFile(entryPath(date), 'utf8');
  cacheSearchText(date, `${date}\n${content}`.toLocaleLowerCase('zh-CN'));
  return parseEntry(date, content);
});

ipcMain.handle('diary:read-image', async (_event, date, source) => {
  const { target } = imagePath(date, source);
  const details = await stat(target);
  if (!details.isFile() || details.size > MAX_IMAGE_SIZE) throw new Error('图片不能超过 12 MB');
  return `diary-image://local/${date}?source=${encodeURIComponent(source)}&generation=${diaryGeneration}&version=${Math.trunc(details.mtimeMs)}`;
});

ipcMain.handle('diary:write', async (_event, date, content) => {
  if (typeof content !== 'string') throw new Error('日记内容无效');
  if (Buffer.byteLength(content, 'utf8') > MAX_CONTENT_SIZE) throw new Error('日记内容不能超过 2 MB');
  const target = entryPath(date);
  const yearDirectory = dirname(target);
  const temporary = join(yearDirectory, `.${date}.${process.pid}.tmp`);
  await mkdir(yearDirectory, { recursive: true });
  await writeFile(temporary, content, 'utf8');
  await rename(temporary, target);
  cacheSearchText(date, `${date}\n${content}`.toLocaleLowerCase('zh-CN'));
  refreshAnalysisDate(date);
  return { saved: true };
});

ipcMain.handle('diary:delete', async (_event, date) => {
  if (!isValidDate(date)) throw new Error('日期无效');
  const root = requireRoot();
  const result = await queueTrashMutation(() => moveEntryToTrash(root, date));
  deleteCachedSearchText(date);
  removeAnalysisDate(date);
  return result;
});

ipcMain.handle('diary:restore-trash', async (_event, id) => {
  const root = requireRoot();
  const result = await queueTrashMutation(() => restoreTrashEntry(root, id));
  refreshAnalysisDate(result.date);
  return result;
});

ipcMain.handle('diary:search', async (_event, query) => {
  const needle = String(query || '').trim().toLocaleLowerCase('zh-CN').slice(0, 200);
  const dates = await listDates();
  if (!needle) return dates;
  const matches = await mapWithConcurrency(dates, 12, async (date) => {
    const searchable = await searchableEntry(date);
    return searchable?.includes(needle) ? date : null;
  });
  return matches.filter(Boolean);
});

ipcMain.handle('diary:open-directory', async () => {
  const error = await shell.openPath(requireRoot());
  if (error) throw new Error(error);
  return true;
});

app.whenReady().then(async () => {
  await loadConfig();
  await replaceAnalysisService(diaryRoot);
  nativeTheme.themeSource = appConfig.darkMode ? 'dark' : 'light';
  protocol.handle('diary-image', handleDiaryImageRequest);
  createWindow();
  app.on('activate', () => {
    if (BrowserWindow.getAllWindows().length === 0) createWindow();
  });
});

app.on('window-all-closed', () => {
  if (process.platform !== 'darwin') app.quit();
});

app.on('before-quit', () => {
  void analysisService?.close();
});
