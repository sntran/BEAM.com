// The release of a native app.com for the WebAssembly runtime: the same
// file that runs natively runs in the VM of worker.js (Workers, Deno, a
// web page). "beam.com INPUT -o app.com" writes the edge part of the file
// into its zip, under .wasm/ (beam_com_wasm:overlay/4): .release.json
// (the boot of the VM, and the runtime of the build), the application
// wasm_host, the boot script with wasm_host, and the modules in the place
// of NIFs.
//
// appRelease(read, size, { runtime }) gives the release as release.bin
// gives it (an ArrayBuffer, see unpack in worker.js): the files of lib/
// and releases/ of the zip, with the files of .wasm/ in their place, and
// .release.json first.
// - read(at, n): n bytes (a Uint8Array) at the offset at of app.com: a
//   file, a range of a URL, or bytes in memory (bytesReader).
// - size: the size of app.com in bytes.
// - runtime: the identity of this runtime (the text of runtime-id.js of
//   DIR, beam_com_wasm:runtime_id/1). With it, a file for another runtime
//   is an error.
// It reads three parts: the end of the file, the central directory, and
// the span of the release (the edge part is at the end of it).
//
// appFiles(read, size, { runtime }) gives the same files with no copy:
// {meta, files, byteLength, buffers, statics}, which worker.js takes in
// the place of release.bin.
// - files: [path, bytes] for each file of the release. A stored entry is a
//   view of the bytes that read gives (with bytesReader, of app.com).
// - buffers: the ArrayBuffers of these bytes. A file of the VM in another
//   buffer is a file that the boot wrote (the snapshot keeps it).
// - statics: the static files of a Phoenix app (lib/NAME-VSN/priv/static,
//   NAME the name of the release), a Map of path to {data, size, crc, deflated}, which
//   the host serves before the VM (worker.js). They are not in files,
//   except cache_manifest.json, which Phoenix reads at its start.
//
// appStatics(read, size, { runtime }) gives only that Map, with no read and
// no check of the other files: the front of a Worker (cloudflare/index.js)
// serves the static files with no VM. The check of the CRC-32 of each file
// of the release cost 80 to 180 ms of CPU time for a release of 16 MB, and
// the front pays it in each new isolate.
//
// The zip of beam.com stores each .beam file as a gzip file (the loader of
// ERTS reads it so, beam_com_zip), so it is a view too. A deflated .beam
// entry (an older app.com) becomes a gzip file with the same data, with
// no inflate. Each other entry is checked with its CRC-32.

const text = new TextDecoder();
const u16 = (b, i) => b[i] | (b[i + 1] << 8);
const u32 = (b, i) => (b[i] | (b[i + 1] << 8) | (b[i + 2] << 16) | (b[i + 3] << 24)) >>> 0;
const fail = (message) => { throw new Error(`app.com: ${message}`); };

const LOCAL = 0x04034b50, CENTRAL = 0x02014b50, END = 0x06054b50;
const STORED = 0, DEFLATED = 8;
// The end record (22 bytes) and a comment of at most 65535 bytes.
const TAIL = 22 + 0xffff;

const CRC = new Uint32Array(256).map((_, n) => {
  let c = n;
  for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
  return c >>> 0;
});

export function crc32(b) {
  let c = 0xffffffff;
  for (let i = 0; i < b.length; i++) c = CRC[(c ^ b[i]) & 0xff] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
}

// A reader of bytes in memory (an ArrayBuffer or a typed array).
export function bytesReader(bytes) {
  const b = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes.buffer ?? bytes, bytes.byteOffset ?? 0, bytes.byteLength);
  return { size: b.length, read: async (at, n) => b.subarray(at, at + n) };
}

// The central directory: {entries, cdAt}, where each entry is {name,
// method, crc, csize, size, offset}.
export async function zipEntries(read, size) {
  const n = Math.min(size, TAIL);
  const tail = await read(size - n, n);
  if (tail.length !== n) fail('a short read at the end of the file');
  // The last end record whose comment ends the file.
  let e = -1;
  for (let i = n - 22; i >= 0; i--) {
    if (u32(tail, i) === END && i + 22 + u16(tail, i + 20) === n) { e = i; break; }
  }
  if (e < 0) fail('not a zip file (no end of central directory)');
  const count = u16(tail, e + 10), cdSize = u32(tail, e + 12), cdAt = u32(tail, e + 16);
  if (count === 0xffff || cdAt === 0xffffffff || cdSize === 0xffffffff) fail('a zip64 file is not supported');
  if (cdAt + cdSize > size) fail('the central directory is outside the file');
  const cd = await read(cdAt, cdSize);
  const entries = [];
  for (let i = 0, k = 0; k < count; k++) {
    if (i + 46 > cd.length || u32(cd, i) !== CENTRAL) fail('a bad central directory');
    const nlen = u16(cd, i + 28), xlen = u16(cd, i + 30), clen = u16(cd, i + 32);
    entries.push({
      name: text.decode(cd.subarray(i + 46, i + 46 + nlen)), method: u16(cd, i + 10),
      crc: u32(cd, i + 16), csize: u32(cd, i + 20), size: u32(cd, i + 24), offset: u32(cd, i + 42),
    });
    i += 46 + nlen + xlen + clen;
  }
  return { entries, cdAt };
}

async function inflate(raw) {
  const s = new Blob([raw]).stream().pipeThrough(new DecompressionStream('deflate-raw'));
  return new Uint8Array(await new Response(s).arrayBuffer());
}

// The same deflate data in a gzip file: a header of 10 bytes, the data,
// the CRC-32 and the size.
function gzipOf(raw, e) {
  const out = new Uint8Array(10 + raw.length + 8);
  out.set([0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 255]);
  out.set(raw, 10);
  const v = new DataView(out.buffer);
  v.setUint32(10 + raw.length, e.crc, true);
  v.setUint32(14 + raw.length, e.size, true);
  return out;
}

// The data of the entry e, in span (the bytes of the file from offset base).
// unzip: the inflate of a deflated entry.
async function entryData(span, base, e, unzip = inflate) {
  const h = e.offset - base;
  if (h < 0 || h + 30 > span.length || u32(span, h) !== LOCAL) fail(`${e.name}: no local header`);
  const start = h + 30 + u16(span, h + 26) + u16(span, h + 28);
  if (start + e.csize > span.length) fail(`${e.name}: the data is outside the file`);
  const raw = span.subarray(start, start + e.csize);
  if (e.method === DEFLATED && e.name.endsWith('.beam')) return gzipOf(raw, e);
  let d;
  if (e.method === STORED) d = raw;
  else if (e.method === DEFLATED) d = await unzip(raw);
  else fail(`${e.name}: the compression method ${e.method} is not supported`);
  if (d.length !== e.size || crc32(d) !== e.crc) fail(`${e.name}: the CRC-32 does not match`);
  return d;
}

const EDGE = '.wasm/';

// A file of lib/APP-VSN/priv for a CPU: a NIF library or a library of
// Linux, macOS or Windows (NAME.so, NAME.so.N, NAME.dylib, NAME.dll), a
// native NIF object, an AOT file, or a file of the build of a platform of
// a precompiled NIF (a folder beam_com-PLATFORM). The runtime runs only
// the .wasm file of a NIF library and no code of a CPU, so the release
// has none of them (native_file/1 of beam_com_wasm has the same rule).
const NATIVE = /\.(so(\.[0-9]+)*|dylib|dll|x86_64\.o|aarch64\.o|x86_64\.aot|aarch64\.aot)$/;
export function native(name) {
  const parts = name.split('/');
  if (parts[0] !== 'lib' || parts[2] !== 'priv' || parts.length < 4) return false;
  return NATIVE.test(parts[parts.length - 1]) || parts.slice(3, -1).some((d) => d.startsWith('beam_com-'));
}

const inRelease = (name) => (name.startsWith('lib/') && !native(name)) || name.startsWith('releases/') || name.startsWith(EDGE);

export async function appRelease(read, size, options = {}) {
  const { meta, files } = await appFiles(read, size, { ...options, statics: false });
  return pack(meta, files);
}

// options.inflate: the inflate of a deflated entry, (raw) => bytes. The
// default uses DecompressionStream, which the global scope of a Worker
// cannot use (cloudflare/release.js gives inflateRawSync of node:zlib).
export async function appFiles(read, size, { runtime, statics: split = true, inflate: unzip = inflate } = {}) {
  const { want, json, lo, span, meta, release } = await releaseHead(read, size, runtime, unzip);
  const prefix = split && staticPrefix(release, want);
  const statics = new Map();
  const files = new Map();
  for (const e of want) {
    if (e.name.startsWith(EDGE)) continue;
    if (prefix && isStatic(e, prefix)) {
      statics.set(e.name.slice(prefix.length - 1), staticEntry(span, lo, e));
      continue;
    }
    files.set(e.name, await entryData(span, lo, e, unzip));
  }
  for (const e of want) if (e.name.startsWith(EDGE) && e !== json) files.set(e.name.slice(EDGE.length), await entryData(span, lo, e, unzip));
  const list = [...files];
  return {
    meta, files: list, statics,
    byteLength: list.reduce((n, [, d]) => n + d.length, meta.length),
    buffers: new Set([meta.buffer, ...list.map(([, d]) => d.buffer)]),
  };
}

export async function appStatics(read, size, { runtime, inflate: unzip = inflate } = {}) {
  const { want, lo, span, release } = await releaseHead(read, size, runtime, unzip);
  const prefix = staticPrefix(release, want);
  const statics = new Map();
  if (prefix) for (const e of want) if (isStatic(e, prefix)) statics.set(e.name.slice(prefix.length - 1), staticEntry(span, lo, e));
  return statics;
}

// The entries of the release, the span of their bytes (one read, up to the
// central directory), and .release.json, which must be of the runtime.
async function releaseHead(read, size, runtime, unzip) {
  const { entries, cdAt } = await zipEntries(read, size);
  const want = entries.filter((e) => inRelease(e.name) && !e.name.endsWith('/'));
  const json = want.find((e) => e.name === `${EDGE}.release.json`);
  if (!json) fail('no edge part (.wasm/.release.json): build it with a beam.com that has the WebAssembly runtime, and without --no-edge');
  const lo = Math.min(...want.map((e) => e.offset));
  const span = await read(lo, cdAt - lo);
  if (span.length !== cdAt - lo) fail('a short read of the release');
  const meta = await entryData(span, lo, json, unzip);
  const release = JSON.parse(text.decode(meta));
  if (runtime && release.runtime !== runtime) {
    fail(`it was built for the runtime ${String(release.runtime).slice(0, 12)}, and this runtime is ${runtime.slice(0, 12)}: `
         + 'use the runtime of the beam.com that built it');
  }
  return { want, json, lo, span, meta, release };
}

// The static files of a Phoenix app (PHX_SERVER in the environment of the
// release): lib/NAME-VSN/priv/static/, for the application with the name
// of the release, or null. Plug.Static serves them at the root of the site.
function staticPrefix(release, want) {
  const app = release.env?.PHX_SERVER === 'true' && typeof release.name === 'string' && `lib/${release.name}-`;
  return (app && want.map((e) => /^lib\/[^/]+\/priv\/static\//.exec(e.name)?.[0])
    .find((p) => p?.startsWith(app) && /^[0-9]/.test(p.slice(app.length)))) || null;
}

// A static file of the prefix. cache_manifest.json stays in the release:
// Phoenix reads it at its start.
const isStatic = (e, prefix) => e.name.startsWith(prefix) && e.name !== `${prefix}cache_manifest.json`;

// A static file: its bytes in the zip (stored or deflated), not checked
// here (the host checks the CRC-32 when it inflates them).
function staticEntry(span, base, e) {
  const h = e.offset - base;
  if (h < 0 || h + 30 > span.length || u32(span, h) !== LOCAL) fail(`${e.name}: no local header`);
  const start = h + 30 + u16(span, h + 26) + u16(span, h + 28);
  if (start + e.csize > span.length) fail(`${e.name}: the data is outside the file`);
  if (e.method !== STORED && e.method !== DEFLATED) fail(`${e.name}: the compression method ${e.method} is not supported`);
  return { data: span.subarray(start, start + e.csize), size: e.size, crc: e.crc, deflated: e.method === DEFLATED };
}

// release.bin: "BEAMFS1\n", then (length, path, length, data) for each
// file, with .release.json first.
function pack(meta, files) {
  const enc = new TextEncoder();
  const parts = [['.release.json', meta], ...files].map(([p, d]) => [enc.encode(p), d]);
  const out = new Uint8Array(8 + parts.reduce((s, [p, d]) => s + 8 + p.length + d.length, 0));
  const v = new DataView(out.buffer);
  out.set(enc.encode('BEAMFS1\n'));
  let i = 8;
  for (const [p, d] of parts) {
    v.setUint32(i, p.length); out.set(p, i + 4); i += 4 + p.length;
    v.setUint32(i, d.length); out.set(d, i + 4); i += 4 + d.length;
  }
  return out.buffer;
}
