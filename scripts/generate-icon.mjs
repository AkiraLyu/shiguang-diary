import { mkdir, writeFile } from 'node:fs/promises';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { deflateSync } from 'node:zlib';

const SIZE = 512;
const ROOT = dirname(dirname(fileURLToPath(import.meta.url)));
const pixels = Buffer.alloc(SIZE * SIZE * 4);

function insideRoundedRect(x, y, left, top, width, height, radius) {
  const right = left + width - 1;
  const bottom = top + height - 1;
  const nearestX = Math.max(left + radius, Math.min(x, right - radius));
  const nearestY = Math.max(top + radius, Math.min(y, bottom - radius));
  const dx = x - nearestX;
  const dy = y - nearestY;
  return dx * dx + dy * dy <= radius * radius;
}

function paint(test, color) {
  for (let y = 0; y < SIZE; y += 1) {
    for (let x = 0; x < SIZE; x += 1) {
      if (!test(x, y)) continue;
      const offset = (y * SIZE + x) * 4;
      pixels[offset] = color[0];
      pixels[offset + 1] = color[1];
      pixels[offset + 2] = color[2];
      pixels[offset + 3] = color[3] ?? 255;
    }
  }
}

paint((x, y) => insideRoundedRect(x, y, 16, 16, 480, 480, 122), [101, 85, 143]);
paint((x, y) => insideRoundedRect(x, y, 126, 92, 270, 330, 28), [250, 248, 252]);
paint((x, y) => insideRoundedRect(x, y, 126, 334, 270, 88, 28), [229, 219, 247]);
paint((x, y) => insideRoundedRect(x, y, 155, 360, 241, 62, 24), [250, 248, 252]);
paint((x, y) => insideRoundedRect(x, y, 180, 170, 160, 18, 9), [189, 175, 219]);
paint((x, y) => insideRoundedRect(x, y, 180, 214, 122, 18, 9), [211, 200, 232]);
paint((x, y) => insideRoundedRect(x, y, 180, 258, 146, 18, 9), [211, 200, 232]);

const crcTable = Array.from({ length: 256 }, (_, value) => {
  let crc = value;
  for (let bit = 0; bit < 8; bit += 1) crc = (crc & 1) ? 0xedb88320 ^ (crc >>> 1) : crc >>> 1;
  return crc >>> 0;
});

function crc32(buffer) {
  let crc = 0xffffffff;
  for (const byte of buffer) crc = crcTable[(crc ^ byte) & 0xff] ^ (crc >>> 8);
  return (crc ^ 0xffffffff) >>> 0;
}

function chunk(type, data) {
  const name = Buffer.from(type);
  const length = Buffer.alloc(4);
  length.writeUInt32BE(data.length);
  const checksum = Buffer.alloc(4);
  checksum.writeUInt32BE(crc32(Buffer.concat([name, data])));
  return Buffer.concat([length, name, data, checksum]);
}

const header = Buffer.alloc(13);
header.writeUInt32BE(SIZE, 0);
header.writeUInt32BE(SIZE, 4);
header[8] = 8;
header[9] = 6;

const scanlines = Buffer.alloc((SIZE * 4 + 1) * SIZE);
for (let y = 0; y < SIZE; y += 1) {
  const target = y * (SIZE * 4 + 1);
  scanlines[target] = 0;
  pixels.copy(scanlines, target + 1, y * SIZE * 4, (y + 1) * SIZE * 4);
}

const png = Buffer.concat([
  Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]),
  chunk('IHDR', header),
  chunk('IDAT', deflateSync(scanlines, { level: 9 })),
  chunk('IEND', Buffer.alloc(0))
]);

const target = join(ROOT, 'build', 'icon.png');
await mkdir(dirname(target), { recursive: true });
await writeFile(target, png);
console.log(`Generated ${target}`);
