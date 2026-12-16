// MODS films (2026-12-15): packs the `clip` recordings (clip-<key>.raw, written beside the exe by the self-played tests)
// into mods_clip_data.h, the blob mods_clip.cc plays. Each picture is stored as runs of pixels changed from the one before.
//   node pack-clips.js <out mods_clip_data.h> <clip-a.raw> [clip-b.raw ...]      the key = the file name without clip- / .raw
// Format: see mods_clip.cc. The same tool for Fallout 1 and 2 (each game packs its own films).
const fs = require('fs');
const path = require('path');

const [outPath, ...files] = process.argv.slice(2);
if (!outPath || files.length === 0) {
  console.log('usage: node pack-clips.js <out .h> <clip-*.raw>...');
  process.exit(2);
}

const KEY = 24;
const ENTRY = KEY + 12;
const films = files.map((f) => {
  const b = fs.readFileSync(f);
  if (b.toString('latin1', 0, 4) !== 'RTCL') throw new Error(f + ': not a clip');
  const w = b.readUInt32LE(4), h = b.readUInt32LE(8), n = b.readUInt32LE(12), every = b.readUInt32LE(16);
  const key = path.basename(f).replace(/^clip-/, '').replace(/\.raw$/, '');
  if (key.length >= KEY) throw new Error(key + ': key too long');
  const size = w * h;
  const chunks = [];
  let prev = Buffer.alloc(size);
  for (let i = 0; i < n; i++) {
    const cur = b.subarray(20 + i * size, 20 + (i + 1) * size);
    const runs = [];
    let p = 0;
    while (p < size) {
      let start = p;
      while (start < size && cur[start] === prev[start]) start++;
      if (start >= size) break;
      let end = start + 1;
      // A run goes on over a few unchanged pixels: a new run costs 4 bytes.
      for (;;) {
        while (end < size && cur[end] !== prev[end]) end++;
        let gap = end;
        while (gap < size && gap - end < 5 && cur[gap] === prev[gap]) gap++;
        if (gap < size && gap - end < 5 && end < size) {
          end = gap + 1;
          continue;
        }
        break;
      }
      runs.push([start - p, cur.subarray(start, end)]);
      p = end;
    }
    const head = Buffer.alloc(4);
    head.writeUInt32LE(runs.length, 0);
    chunks.push(head);
    for (const [keep, fresh] of runs) {
      const r = Buffer.alloc(4);
      r.writeUInt16LE(keep, 0);
      r.writeUInt16LE(fresh.length, 2);
      chunks.push(r, fresh);
    }
    prev = Buffer.from(cur);
  }
  return { key, w, h, n, every, data: Buffer.concat(chunks) };
});

const table = Buffer.alloc(8 + films.length * ENTRY);
table.write('RTCB', 0, 'latin1');
table.writeUInt32LE(films.length, 4);
let offset = table.length;
films.forEach((f, i) => {
  const e = 8 + i * ENTRY;
  table.write(f.key, e, 'latin1');
  table.writeUInt16LE(f.w, e + KEY);
  table.writeUInt16LE(f.h, e + KEY + 2);
  table.writeUInt16LE(f.n, e + KEY + 4);
  table.writeUInt16LE(f.every, e + KEY + 6);
  table.writeUInt32LE(offset, e + KEY + 8);
  offset += f.data.length;
});
const blob = Buffer.concat([table, ...films.map((f) => f.data)]);

// Brotli at its best (the films repeat themselves: about a sixth); mods_clip.cc unpacks it once.
const zlib = require('zlib');
const packed = zlib.brotliCompressSync(blob, {
  params: {
    [zlib.constants.BROTLI_PARAM_QUALITY]: 11,
    [zlib.constants.BROTLI_PARAM_LGWIN]: 24,
    [zlib.constants.BROTLI_PARAM_SIZE_HINT]: blob.length,
  },
});
const lines = [];
for (let i = 0; i < packed.length; i += 40) lines.push(Array.from(packed.subarray(i, i + 40)).join(','));
fs.writeFileSync(outPath, `// Made by .claude/tools/autotest/pack-clips.js out of ${films.map((f) => f.key).join(', ')}. Do not edit.
// Brotli-packed; mods_clip.cc unpacks it.
static const unsigned char mods_clip_br[] = {
${lines.join(',\n')}
};
static const size_t mods_clip_br_size = ${packed.length};
static const size_t mods_clip_raw_size = ${blob.length};
`);
films.forEach((f) => console.log(`${f.key}: ${f.w}x${f.h} x${f.n} every ${f.every} ms -> ${f.data.length} bytes`));
console.log(`blob ${blob.length} bytes, packed ${packed.length}`);
