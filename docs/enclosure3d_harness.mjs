// Headless harness for enclosure3d.html: extracts the script, stubs the DOM/canvas,
// then runs the check functions from enclosure3d_check.js and enclosure3d_print_check.js.
// Запуск: node docs/enclosure3d_harness.mjs
import fs from 'node:fs';
import vm from 'node:vm';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const dir = path.dirname(fileURLToPath(import.meta.url));
const html = fs.readFileSync(path.join(dir, 'enclosure3d.html'), 'utf8');
const start = html.indexOf('<script>') + '<script>'.length;
const end = html.indexOf('</script>');
let src = html.slice(start, end);

// отрезаем WebGL-часть: ей нужен настоящий браузер
const cut = src.indexOf('// ---------- WebGL ----------');
if (cut > 0) src = src.slice(0, cut);

// заглушка canvas 2d
const ctxStub = () => {
  const noop = () => { };
  return new Proxy({}, {
    get(t, k) {
      if (k === 'canvas') return { width: 1, height: 1 };
      if (k === 'measureText') return () => ({ width: 0 });
      if (k in t) return t[k];
      return noop;
    },
    set(t, k, v) { t[k] = v; return true; },
  });
};
const canvasStub = () => ({ width: 1, height: 1, height_: 1, getContext: () => ctxStub(), style: {} });

const document = {
  createElement: tag => (tag === 'canvas' ? canvasStub() : { style: {}, appendChild() { }, classList: { toggle() { }, add() { }, remove() { } }, dataset: {} }),
  getElementById: () => ({ style: {}, appendChild() { }, classList: { toggle() { }, add() { }, remove() { } }, dataset: {}, querySelectorAll: () => [], innerHTML: '', textContent: '', onclick: null }),
  querySelectorAll: () => [],
  createTextNode: t => ({ t }),
};

const sandbox = {
  document, window: { devicePixelRatio: 1, location: { hash: '' } }, performance: { now: () => Date.now() },
  history: { replaceState() { } }, location: { hash: '' }, navigator: { userAgent: 'node' },
  console, TextEncoder, TextDecoder, requestAnimationFrame: () => 0, setTimeout, clearTimeout,
  Math, JSON, Date, Float32Array, Uint32Array, Uint8Array, DataView, ArrayBuffer, Map, Set, Number, String, Object, Array, Error, isNaN, parseFloat, parseInt, Proxy, Reflect, Symbol, BigInt, Infinity, NaN, undefined,
};
sandbox.globalThis = sandbox;
vm.createContext(sandbox);
vm.runInContext(src, sandbox, { filename: 'enclosure3d.inline.js' });

// проверочные скрипты: оборачиваем в функцию без аргументов
const runCheck = file => {
  const txt = fs.readFileSync(path.join(dir, file), 'utf8');
  const body = txt.slice(txt.lastIndexOf('() =>') + 5).trim().replace(/;$/, '');
  const src2 = body.startsWith('{') ? `(function()${body})` : `(${body})`;
  const fn = vm.runInContext(src2, sandbox, { filename: file });
  try { return fn() || []; } catch (e) { return [`ИСКЛЮЧЕНИЕ: ${e.stack}`]; }
};

let fail = 0;
for (const f of ['enclosure3d_check.js', 'enclosure3d_print_check.js', 'enclosure3d_stl_check.js']) {
  const bad = runCheck(f);
  console.log(`\n=== ${f}: ${bad.length ? bad.length + ' провалов' : 'всё хорошо'}`);
  for (const b of bad) { console.log('  ✗ ' + b); fail++; }
}
process.exit(fail ? 1 : 0);
