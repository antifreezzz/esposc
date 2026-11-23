// Дамп геометрии варианта «Каркас»: листы шаблона, отверстия задней панели, стойки.
import fs from 'node:fs';
import vm from 'node:vm';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const dir = path.dirname(fileURLToPath(import.meta.url));
const html = fs.readFileSync(path.join(dir, 'enclosure3d.html'), 'utf8');
const src = html.slice(html.indexOf('<script>') + 8, html.indexOf('</script>')).slice(0, html.slice(html.indexOf('<script>') + 8, html.indexOf('</script>')).indexOf('// ---------- WebGL ----------'));

const ctxStub = () => new Proxy({}, { get: (t, k) => (k === 'measureText' ? () => ({ width: 0 }) : k in t ? t[k] : () => { }), set: (t, k, v) => (t[k] = v, true) });
const document = {
  createElement: tag => (tag === 'canvas' ? { width: 1, height: 1, getContext: () => ctxStub(), style: {} } : { style: {}, classList: { toggle() { }, add() { }, remove() { } }, dataset: {} }),
  getElementById: () => ({ style: {}, classList: { toggle() { }, add() { }, remove() { } }, dataset: {}, querySelectorAll: () => [], innerHTML: '', textContent: '' }),
  querySelectorAll: () => [],
};
const sandbox = { document, window: { devicePixelRatio: 1 }, performance: { now: () => 0 }, history: { replaceState() { } }, location: { hash: '' }, console, TextEncoder, TextDecoder, Math, JSON, Date, Float32Array, Uint32Array, Uint8Array, DataView, ArrayBuffer, Map, Set, Proxy };
sandbox.globalThis = sandbox;
vm.createContext(sandbox);
vm.runInContext(src, sandbox, { filename: 'inline.js' });

const sc = sandbox.buildScene('plateFrame', 'dac', 'combo');
console.log('X,Y =', sc.X, sc.Y, 'H =', sc.H, 'dims:', sc.dims);
console.log('\n--- части ---');
for (const p of sc.parts) console.log(`  ${p.name}  [${p.group}]  geos=${[...p.geos.keys()].join(',')}`);

console.log('\n--- листы шаблона ---');
for (const s of sandbox.templateSheets(sc)) {
  console.log(`  ${s.name}: ${s.w.toFixed(1)} x ${s.h.toFixed(1)} x ${s.thick.toFixed(1)}  сквоз=${s.through.length} карм=${s.pockets.length} ребер=${s.ribs.length} меток=${s.marks.length}`);
  for (const h of s.through) console.log(`      сквоз: ${h.round ? '⌀' + h.round : h.bw.toFixed(1) + 'x' + h.bh.toFixed(1)} @ (${h.cx.toFixed(1)}, ${h.cy.toFixed(1)})`);
  for (const h of s.pockets) console.log(`      карман: ${h.round ? '⌀' + h.round : h.bw.toFixed(1) + 'x' + h.bh.toFixed(1)} @ (${h.cx.toFixed(1)}, ${h.cy.toFixed(1)})`);
}

console.log('\n--- задняя панель: слои ---');
const rear = sc.parts.find(p => p.name === 'Задняя панель');
for (const [m, g] of rear.geos) {
  console.log(`  ${m.name}: rec=${(g.rec || []).length}`);
  for (const r of g.rec || []) console.log(`     outer=${r.outer.length} holes=${r.holes.length} d=${r.d} F.o=${r.F.o.map(v => v.toFixed(1))}`);
}

console.log('\n--- нижний каркас: слои ---');
const fr = sc.parts.find(p => p.name === 'Нижний каркас');
for (const [m, g] of fr.geos) {
  console.log(`  ${m.name}: rec=${(g.rec || []).length}`);
  for (const r of g.rec || []) console.log(`     d=${r.d} F.o=${r.F.o.map(v => v.toFixed(1))} outer=${r.outer.length} holes=${r.holes.length}`);
}

console.log('\n--- полноразмерные стойки ---');
for (const post of sc.parts.filter(p => p.name.startsWith('Стойка '))) {
  console.log(`  ${post.name}`);
  for (const [m, g] of post.geos) {
    console.log(`    ${m.name}: rec=${(g.rec || []).length}`);
    for (const r of g.rec || []) console.log(`       d=${r.d} F.o=${r.F.o.map(v => v.toFixed(1))} outer=${r.outer.length} holes=${r.holes.length}`);
  }
}

console.log('\n--- таблица ---');
for (const [n, v, note] of sc.table) console.log(`  ${n}: ${v} (${note})`);
