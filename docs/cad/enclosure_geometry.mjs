// Emit the source profiles from the browser model before they are triangulated.
import fs from 'node:fs';
import vm from 'node:vm';

const html = fs.readFileSync(new URL('../enclosure3d.html', import.meta.url), 'utf8');
const start = html.indexOf('<script>') + '<script>'.length;
const end = html.indexOf('// ---------- WebGL ----------', start);
const ctx = new Proxy({}, {
  get: (_, key) => key === 'measureText' ? () => ({ width: 0 }) : () => {},
});
const sandbox = vm.createContext({
  document: { createElement: () => ({ getContext: () => ctx }) },
  TextEncoder,
  TextDecoder,
});

const insert = process.argv[2] ?? 'combo';
if (!['combo', 'blank'].includes(insert)) throw new Error('Expected combo or blank insert');
const extract = vm.runInContext(html.slice(start, end) + `
  (insert) => {
    extrude = (geo, F, outer, holes, d) => {
      if (!geo.rec) geo.rec = [];
      geo.rec.push({ F, outer, holes, d });
    };
    GP.S = 86.5;
    return ['plate', 'plateFrame'].map(form => {
      const scene = buildScene(form, 'dac', insert);
      return {
        form, insert, height: scene.H, thickness: T, panel: GP, insertBounds: INS,
        parts: scene.parts.filter(part => !['dim', 'wire', 'ribbon'].includes(part.group)).map(part => ({
          name: part.name,
          layers: [...part.geos].flatMap(([material, geo]) =>
            (geo.rec ?? []).filter(record => Math.abs(record.d) > 1e-7)
              .map(record => ({ ...record, material: material.name }))),
        })),
      };
    });
  }`, sandbox, { filename: 'enclosure3d.html' });
process.stdout.write(JSON.stringify(extract(insert)));
