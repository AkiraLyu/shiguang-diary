import { constants } from 'node:fs';
import { copyFile, mkdir, stat } from 'node:fs/promises';
import { basename, extname, join } from 'node:path';

export const IMPORTABLE_IMAGE_EXTENSIONS = Object.freeze(['png', 'jpg', 'jpeg', 'gif', 'webp', 'avif']);

export function safeMediaFilename(filePath) {
  const original = basename(filePath);
  const extension = extname(original).toLowerCase();
  const rawStem = original.slice(0, Math.max(0, original.length - extname(original).length));
  const stem = rawStem
    .normalize('NFC')
    .replace(/[<>:"/\\|?*#%\u0000-\u001f]/g, '-')
    .replace(/\s+/g, ' ')
    .replace(/^\.+|\.+$/g, '')
    .trim()
    .slice(0, 100) || 'image';
  return `${stem}${extension}`;
}

export async function copyImageIntoDiary({ diaryRoot, date, sourcePath, maxSize }) {
  const details = await stat(sourcePath);
  if (!details.isFile()) throw new Error('请选择图片文件');
  if (details.size > maxSize) throw new Error('图片不能超过 12 MB');

  const extension = extname(sourcePath).toLowerCase().slice(1);
  if (!IMPORTABLE_IMAGE_EXTENSIONS.includes(extension)) throw new Error('不支持此图片格式');

  const directory = join(diaryRoot, '0.media', date);
  await mkdir(directory, { recursive: true });
  const safeName = safeMediaFilename(sourcePath);
  const safeExtension = extname(safeName);
  const stem = safeName.slice(0, -safeExtension.length);

  for (let suffix = 0; suffix < 10000; suffix += 1) {
    const filename = suffix ? `${stem}-${suffix + 1}${safeExtension}` : safeName;
    const target = join(directory, filename);
    try {
      await copyFile(sourcePath, target, constants.COPYFILE_EXCL);
    } catch (error) {
      if (error.code === 'EEXIST') continue;
      throw error;
    }

    return {
      filename,
      alt: stem,
      path: `../0.media/${date}/${filename}`
    };
  }
  throw new Error('同名图片过多，无法导入');
}
