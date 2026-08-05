import { createServer } from 'node:http';
import { readFile, readdir, mkdir, writeFile } from 'node:fs/promises';
import { dirname, extname, join, resolve, sep } from 'node:path';
import { fileURLToPath } from 'node:url';
import { AnalysisService } from './electron/analysis-service.mjs';
import { listTrashEntries, moveEntryToTrash, restoreTrashEntry } from './electron/trash-store.mjs';

const ROOT = dirname(fileURLToPath(import.meta.url));
const PUBLIC_ROOT = join(ROOT, 'public');
const DIARY_ROOT = join(ROOT, 'Diary');
const PORT = Number.parseInt(process.env.PORT || '4173', 10);
const HOST = process.env.HOST || '127.0.0.1';
const MAX_BODY_SIZE = 2 * 1024 * 1024;
const MAX_SEARCH_CACHE_SIZE = 64 * 1024 * 1024;

const DATE_PATTERN = /^(\d{4})-(\d{2})-(\d{2})$/;
const YEAR_PATTERN = /^\d{4}$/;
const SAFE_IMAGE_EXTENSIONS = new Set(['.png', '.jpg', '.jpeg', '.gif', '.webp', '.avif']);
const searchTextCache = new Map();
let searchTextCacheSize = 0;
let trashMutationChain = Promise.resolve();
const analysisService = new AnalysisService(DIARY_ROOT);

function updateAnalysisDate(date) {
  void analysisService.indexDate(date).catch((error) => console.error('Failed to update analysis index:', error));
}

function deleteAnalysisDate(date) {
  void analysisService.removeDate(date).catch((error) => console.error('Failed to update analysis index:', error));
}

function queueTrashMutation(task) {
  const result = trashMutationChain.catch(() => undefined).then(task);
  trashMutationChain = result.catch(() => undefined);
  return result;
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

const MIME_TYPES = {
  '.css': 'text/css; charset=utf-8',
  '.html': 'text/html; charset=utf-8',
  '.avif': 'image/avif',
  '.gif': 'image/gif',
  '.jpeg': 'image/jpeg',
  '.js': 'text/javascript; charset=utf-8',
  '.jpg': 'image/jpeg',
  '.json': 'application/json; charset=utf-8',
  '.png': 'image/png',
  '.svg': 'image/svg+xml',
  '.webp': 'image/webp',
  '.woff': 'font/woff',
  '.woff2': 'font/woff2',
  '.webmanifest': 'application/manifest+json; charset=utf-8'
};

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

function entryPath(date) {
  if (!isValidDate(date)) return null;
  const year = date.slice(0, 4);
  return join(DIARY_ROOT, year, `${date}.md`);
}

function diaryImagePath(date, source) {
  if (!isValidDate(date) || typeof source !== 'string' || !source || /^[a-z]+:/i.test(source)) return null;
  try {
    const root = resolve(DIARY_ROOT);
    const relative = decodeURIComponent(source.split('#')[0].split('?')[0]);
    const target = resolve(dirname(entryPath(date)), relative);
    if (target !== root && !target.startsWith(`${root}${sep}`)) return null;
    const extension = extname(target).toLowerCase();
    if (!SAFE_IMAGE_EXTENSIONS.has(extension)) return null;
    const mimeType = MIME_TYPES[extension];
    if (!mimeType?.startsWith('image/')) return null;
    return { target, mimeType };
  } catch {
    return null;
  }
}

function sendJson(response, status, data) {
  response.writeHead(status, {
    'Content-Type': 'application/json; charset=utf-8',
    'Cache-Control': 'no-store'
  });
  response.end(JSON.stringify(data));
}

function sendError(response, status, message) {
  sendJson(response, status, { error: message });
}

async function readBody(request) {
  const chunks = [];
  let size = 0;
  for await (const chunk of request) {
    size += chunk.length;
    if (size > MAX_BODY_SIZE) {
      const error = new Error('日记内容不能超过 2 MB');
      error.status = 413;
      throw error;
    }
    chunks.push(chunk);
  }
  return Buffer.concat(chunks).toString('utf8');
}

async function listEntries() {
  await mkdir(DIARY_ROOT, { recursive: true });
  const years = await readdir(DIARY_ROOT, { withFileTypes: true });
  const results = await Promise.all(
    years
      .filter((item) => item.isDirectory() && YEAR_PATTERN.test(item.name))
      .map(async (year) => {
        const files = await readdir(join(DIARY_ROOT, year.name), { withFileTypes: true });
        return files
          .filter((file) => file.isFile() && file.name.endsWith('.md'))
          .map((file) => file.name.slice(0, -3))
          .filter((date) => date.startsWith(`${year.name}-`) && isValidDate(date));
      })
  );
  const dates = results.flat().sort((a, b) => b.localeCompare(a));
  const available = new Set(dates);
  for (const date of searchTextCache.keys()) {
    if (!available.has(date)) deleteCachedSearchText(date);
  }
  return dates;
}

function summarizeEntry(date, content) {
  const normalized = content.replace(/\r\n/g, '\n');
  const fields = { weather: '', location: '' };
  let body = normalized;
  if (normalized.startsWith('---\n')) {
    const closing = normalized.indexOf('\n---', 4);
    if (closing !== -1) {
      const frontmatter = normalized.slice(4, closing).split('\n');
      for (const line of frontmatter) {
        const colon = line.indexOf(':');
        if (colon === -1) continue;
        const key = line.slice(0, colon).trim();
        const value = line.slice(colon + 1).trim();
        if (key === '天气') fields.weather = value;
        if (key === '地点') fields.location = value;
      }
      body = normalized.slice(closing + 4).replace(/^\n+/, '');
    }
  }
  const excerpt = body
    .replace(/```[\s\S]*?```/g, ' ')
    .replace(/[#>*_`\[\]()!-]/g, ' ')
    .replace(/\s+/g, ' ')
    .trim()
    .slice(0, 64);
  return { date, ...fields, excerpt };
}

function extractDiaryImages(content) {
  const pattern = /!\[([^\]]*)\]\((?:<([^>]+)>|([^\s)]+))(?:\s+["'][^"']*["'])?\)/g;
  return [...String(content || '').matchAll(pattern)].map((match) => ({
    alt: match[1] || '日记图片',
    source: match[2] || match[3]
  }));
}

async function listEntrySummaries() {
  const entries = await listEntries();
  return Promise.all(entries.map(async (date) => {
    try {
      return summarizeEntry(date, await readFile(entryPath(date), 'utf8'));
    } catch (error) {
      if (error.code === 'ENOENT') return null;
      throw error;
    }
  })).then((items) => items.filter(Boolean));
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

async function listImageEntries() {
  const dates = await listEntries();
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

async function searchEntries(query) {
  const needle = query.trim().toLocaleLowerCase('zh-CN').slice(0, 200);
  if (!needle) return listEntries();
  const entries = await listEntries();
  const matches = await mapWithConcurrency(entries, 12, async (date) => {
    try {
      let searchable = cachedSearchText(date);
      if (!searchable) {
        const content = await readFile(entryPath(date), 'utf8');
        searchable = `${date}\n${content}`.toLocaleLowerCase('zh-CN');
        cacheSearchText(date, searchable);
      }
      return searchable.includes(needle) ? date : null;
    } catch (error) {
      if (error.code === 'ENOENT') return null;
      throw error;
    }
  });
  return matches.filter(Boolean);
}

async function handleApi(request, response, url) {
  if (url.pathname === '/api/analysis' && request.method === 'GET') {
    const options = {
      startDate: url.searchParams.get('from') || '',
      endDate: url.searchParams.get('to') || '',
      termLimit: Number(url.searchParams.get('terms')) || 40
    };
    sendJson(response, 200, await analysisService.insights(options));
    return true;
  }

  if (url.pathname === '/api/analysis/reindex' && request.method === 'POST') {
    const options = {
      startDate: url.searchParams.get('from') || '',
      endDate: url.searchParams.get('to') || '',
      termLimit: Number(url.searchParams.get('terms')) || 40
    };
    sendJson(response, 200, await analysisService.reindex(options));
    return true;
  }

  const imageMatch = /^\/api\/images\/(\d{4}-\d{2}-\d{2})$/.exec(url.pathname);
  if (imageMatch && request.method === 'GET') {
    const image = diaryImagePath(imageMatch[1], url.searchParams.get('src') || '');
    if (!image) {
      sendError(response, 400, '图片路径无效');
      return true;
    }
    try {
      const content = await readFile(image.target);
      if (content.length > 12 * 1024 * 1024) {
        sendError(response, 413, '图片不能超过 12 MB');
        return true;
      }
      response.writeHead(200, {
        'Content-Type': image.mimeType,
        'Cache-Control': 'private, max-age=300',
        'X-Content-Type-Options': 'nosniff'
      });
      response.end(content);
    } catch (error) {
      if (error.code === 'ENOENT') sendError(response, 404, '图片不存在');
      else throw error;
    }
    return true;
  }

  if (url.pathname === '/api/search' && request.method === 'GET') {
    sendJson(response, 200, { entries: await searchEntries(url.searchParams.get('q') || '') });
    return true;
  }

  if (url.pathname === '/api/gallery' && request.method === 'GET') {
    sendJson(response, 200, { entries: await listImageEntries() });
    return true;
  }

  if (url.pathname === '/api/entries' && request.method === 'GET') {
    const dates = await listEntries();
    sendJson(response, 200, { entries: dates.map((date) => ({ date })) });
    return true;
  }

  if (url.pathname === '/api/trash' && request.method === 'GET') {
    sendJson(response, 200, { entries: await listTrashEntries(DIARY_ROOT) });
    return true;
  }

  const restoreMatch = /^\/api\/trash\/([^/]+)\/restore$/.exec(url.pathname);
  if (restoreMatch && request.method === 'POST') {
    const id = decodeURIComponent(restoreMatch[1]);
    try {
      const result = await queueTrashMutation(() => restoreTrashEntry(DIARY_ROOT, id));
      updateAnalysisDate(result.date);
      sendJson(response, 200, result);
    } catch (error) {
      if (error.code === 'ENOENT') sendError(response, 404, '回收文件不存在');
      else if (error.status === 409) sendError(response, 409, error.message);
      else throw error;
    }
    return true;
  }

  const match = /^\/api\/entries\/(\d{4}-\d{2}-\d{2})$/.exec(url.pathname);
  if (!match) return false;
  const date = match[1];
  const filePath = entryPath(date);
  if (!filePath) {
    sendError(response, 400, '日期无效');
    return true;
  }

  if (request.method === 'GET') {
    try {
      const content = await readFile(filePath, 'utf8');
      cacheSearchText(date, `${date}\n${content}`.toLocaleLowerCase('zh-CN'));
      sendJson(response, 200, { date, content });
    } catch (error) {
      if (error.code === 'ENOENT') sendError(response, 404, '日记不存在');
      else throw error;
    }
    return true;
  }

  if (request.method === 'PUT') {
    const content = await readBody(request);
    await mkdir(dirname(filePath), { recursive: true });
    await writeFile(filePath, content, 'utf8');
    cacheSearchText(date, `${date}\n${content}`.toLocaleLowerCase('zh-CN'));
    updateAnalysisDate(date);
    sendJson(response, 200, { date, saved: true });
    return true;
  }

  if (request.method === 'DELETE') {
    try {
      const result = await queueTrashMutation(() => moveEntryToTrash(DIARY_ROOT, date));
      deleteCachedSearchText(date);
      deleteAnalysisDate(date);
      sendJson(response, 200, result);
    } catch (error) {
      if (error.code === 'ENOENT') sendError(response, 404, '日记不存在');
      else throw error;
    }
    return true;
  }

  sendError(response, 405, '不支持此请求方式');
  return true;
}

function safeStaticPath(pathname) {
  const decoded = decodeURIComponent(pathname);
  const target = resolve(PUBLIC_ROOT, `.${decoded === '/' ? '/index.html' : decoded}`);
  if (target !== PUBLIC_ROOT && !target.startsWith(`${PUBLIC_ROOT}${sep}`)) return null;
  return target;
}

async function serveStatic(response, pathname) {
  const filePath = safeStaticPath(pathname);
  if (!filePath) {
    sendError(response, 403, '禁止访问');
    return;
  }

  try {
    const content = await readFile(filePath);
    response.writeHead(200, {
      'Content-Type': MIME_TYPES[extname(filePath)] || 'application/octet-stream',
      'Cache-Control': extname(filePath) === '.html' ? 'no-cache' : 'public, max-age=3600',
      'X-Content-Type-Options': 'nosniff'
    });
    response.end(content);
  } catch (error) {
    if (error.code === 'ENOENT' || error.code === 'EISDIR') {
      sendError(response, 404, '页面不存在');
    } else {
      throw error;
    }
  }
}

export const server = createServer(async (request, response) => {
  try {
    const url = new URL(request.url, `http://${request.headers.host || 'localhost'}`);
    if (url.pathname.startsWith('/api/')) {
      const handled = await handleApi(request, response, url);
      if (!handled) sendError(response, 404, '接口不存在');
      return;
    }
    if (request.method !== 'GET' && request.method !== 'HEAD') {
      sendError(response, 405, '不支持此请求方式');
      return;
    }
    await serveStatic(response, url.pathname);
  } catch (error) {
    console.error(error);
    if (!response.headersSent) sendError(response, error.status || 500, error.message || '服务器错误');
    else response.end();
  }
});

server.on('close', () => {
  void analysisService.close();
});

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  server.listen(PORT, HOST, () => {
    console.log(`Daylight Diary is running at http://${HOST}:${PORT}`);
  });
}

export { DIARY_ROOT, diaryImagePath, entryPath, isValidDate, listEntries, listEntrySummaries, safeStaticPath, searchEntries, summarizeEntry };
