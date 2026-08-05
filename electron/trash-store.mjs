import { mkdir, readdir, rename, stat } from 'node:fs/promises';
import { join } from 'node:path';

export const TRASH_DIRECTORY_NAME = '.Trash';
export const TRASH_FILE_PATTERN = /^(\d{4}-\d{2}-\d{2})(?:\.(\d+))?\.md$/;

function isValidDate(date) {
  const match = /^(\d{4})-(\d{2})-(\d{2})$/.exec(date);
  if (!match) return false;
  const [, year, month, day] = match;
  const parsed = new Date(`${date}T00:00:00Z`);
  return !Number.isNaN(parsed.getTime())
    && parsed.getUTCFullYear() === Number(year)
    && parsed.getUTCMonth() + 1 === Number(month)
    && parsed.getUTCDate() === Number(day);
}

export function parseTrashId(id) {
  if (typeof id !== 'string') return null;
  const match = TRASH_FILE_PATTERN.exec(id);
  if (!match || !isValidDate(match[1])) return null;
  return { id, date: match[1], sequence: Number(match[2] || 0) };
}

function activeEntryPath(diaryRoot, date) {
  if (!isValidDate(date)) throw new Error('日期无效');
  return join(diaryRoot, date.slice(0, 4), `${date}.md`);
}

function trashDirectory(diaryRoot) {
  return join(diaryRoot, TRASH_DIRECTORY_NAME);
}

async function pathExists(target) {
  try {
    await stat(target);
    return true;
  } catch (error) {
    if (error.code === 'ENOENT') return false;
    throw error;
  }
}

async function nextTrashTarget(diaryRoot, date) {
  const directory = trashDirectory(diaryRoot);
  for (let sequence = 0; ; sequence += 1) {
    const id = sequence ? `${date}.${sequence}.md` : `${date}.md`;
    const target = join(directory, id);
    if (!await pathExists(target)) return { id, target };
  }
}

export async function moveEntryToTrash(diaryRoot, date) {
  const source = activeEntryPath(diaryRoot, date);
  await mkdir(trashDirectory(diaryRoot), { recursive: true });
  const { id, target } = await nextTrashTarget(diaryRoot, date);
  await rename(source, target);
  return { id, date, deleted: true, recoverable: true };
}

export async function listTrashEntries(diaryRoot) {
  let files;
  try {
    files = await readdir(trashDirectory(diaryRoot), { withFileTypes: true });
  } catch (error) {
    if (error.code === 'ENOENT') return [];
    throw error;
  }

  const entries = await Promise.all(files.flatMap((file) => {
    const parsed = file.isFile() ? parseTrashId(file.name) : null;
    if (!parsed) return [];
    return [stat(join(trashDirectory(diaryRoot), parsed.id))
      .then((details) => ({
        ...parsed,
        deletedAt: new Date(details.ctimeMs).toISOString()
      }))
      .catch((error) => {
        if (error.code === 'ENOENT') return null;
        throw error;
      })];
  }));
  return entries.filter(Boolean).sort((left, right) => (
    right.deletedAt.localeCompare(left.deletedAt)
    || right.sequence - left.sequence
    || right.date.localeCompare(left.date)
  ));
}

export async function restoreTrashEntry(diaryRoot, id) {
  const parsed = parseTrashId(id);
  if (!parsed) throw new Error('回收文件无效');
  const target = activeEntryPath(diaryRoot, parsed.date);
  if (await pathExists(target)) {
    const error = new Error('该日期已有日记，无法恢复');
    error.status = 409;
    throw error;
  }
  await mkdir(join(diaryRoot, parsed.date.slice(0, 4)), { recursive: true });
  await rename(join(trashDirectory(diaryRoot), parsed.id), target);
  return { id: parsed.id, date: parsed.date, restored: true };
}
