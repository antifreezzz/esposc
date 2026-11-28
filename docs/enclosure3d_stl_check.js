// Проверка экспорта STL по деталям из enclosure3d.html. Запуск как у enclosure3d_check.js: открыть страницу в Chrome
// или прогнать docs/enclosure3d_harness.mjs. Возвращает список провалов, пустой - всё хорошо.
() => {
  const bad = [];
  const ok = (c, m) => { if (!c) bad.push(m); };
  if (typeof makeStlZip !== 'function' || typeof stlBinary !== 'function' || typeof stlName !== 'function'
    || typeof stlZipName !== 'function' || typeof zipStore !== 'function')
    return ['makeStlZip, stlBinary, stlName, stlZipName или zipStore нет'];

  const td = new TextDecoder();
  // разбор zip без сжатия: локальные заголовки и центральный каталог
  const readZip = z => {
    const dv = new DataView(z.buffer, z.byteOffset, z.byteLength);
    const eocd = z.length - 22;
    ok(dv.getUint32(eocd, true) === 0x06054b50, 'нет конца центрального каталога');
    const n = dv.getUint16(eocd + 10, true), cenOff = dv.getUint32(eocd + 16, true);
    const files = [];
    let o = 0;
    for (let i = 0; i < n; i++) {
      ok(dv.getUint32(o, true) === 0x04034b50, 'нет локального заголовка');
      const size = dv.getUint32(o + 18, true), nl = dv.getUint16(o + 26, true), el = dv.getUint16(o + 28, true);
      const name = td.decode(z.subarray(o + 30, o + 30 + nl)), start = o + 30 + nl + el;
      files.push({ name, data: z.subarray(start, start + size) });
      o = start + size;
    }
    ok(o === cenOff, 'локальные заголовки не сходятся с каталогом');
    const names = [];
    let c = cenOff;
    for (let i = 0; i < n; i++) {
      ok(dv.getUint32(c, true) === 0x02014b50, 'нет записи каталога');
      const nl = dv.getUint16(c + 28, true), el = dv.getUint16(c + 30, true), cl = dv.getUint16(c + 32, true);
      names.push(td.decode(z.subarray(c + 46, c + 46 + nl)));
      c += 46 + nl + el + cl;
    }
    ok(names.join() === files.map(f => f.name).join(), 'имена каталога и заголовков разошлись');
    return files;
  };
  // бинарный STL: размер, нормали, вершины
  const parseStl = data => {
    const dv = new DataView(data.buffer, data.byteOffset, data.byteLength);
    const n = dv.getUint32(80, true);
    ok(data.length === 84 + 50 * n, `размер STL ${data.length}, ждали ${84 + 50 * n} на ${n} граней`);
    const tris = [];
    for (let i = 0; i < n; i++) {
      const b = 84 + i * 50;
      for (let k = 0; k < 3; k++) ok(Number.isFinite(dv.getFloat32(b + k * 4, true)), `нормаль грани ${i} не число`);
      const v = k => [dv.getFloat32(b + 12 + k * 12, true), dv.getFloat32(b + 16 + k * 12, true), dv.getFloat32(b + 20 + k * 12, true)];
      tris.push([v(0), v(1), v(2)]);
    }
    return { n, tris };
  };
  const check = (files, pm, f) => {
    ok(files.length === pm.objects.length, `${f}: ${files.length} файлов на ${pm.objects.length} объектов`);
    const seen = new Set();
    for (let i = 0; i < files.length; i++) {
      const file = files[i], o = pm.objects[i];
      ok(/^[0-9]{2}-[a-z0-9-]+\.stl$/.test(file.name), `${f}: имя «${file.name}» не ASCII-слаг`);
      ok(!seen.has(file.name), `${f}: имя «${file.name}» повторяется`);
      seen.add(file.name);
      const st = parseStl(file.data);
      ok(st.n === o.tris.length, `${f}/${file.name}: ${st.n} граней вместо ${o.tris.length}`);
      const mn = [Infinity, Infinity, Infinity];
      let vol = 0;
      for (const [p, q, r] of st.tris) {
        for (const v of [p, q, r]) for (let k = 0; k < 3; k++) if (v[k] < mn[k]) mn[k] = v[k];
        vol += (p[0] * (q[1] * r[2] - q[2] * r[1]) - p[1] * (q[0] * r[2] - q[2] * r[0]) + p[2] * (q[0] * r[1] - q[1] * r[0])) / 6;
      }
      ok(mn[0] > -1e-3 && mn[0] < 1e-3 && mn[1] > -1e-3 && mn[1] < 1e-3 && mn[2] > -1e-3 && mn[2] < 1e-3,
        `${f}/${file.name}: низ ${mn.map(v => v.toFixed(2))}, не в начале координат`);
      ok(vol > 0, `${f}/${file.name}: объём ${vol.toFixed(0)}, нормали внутрь`);
    }
  };

  const sc = buildScene('plate', 'dac', 'combo');
  const pm = printModel(sc);
  check(readZip(makeStlZip(sc)), pm, 'plate');
  const names = pm.objects.map(o => stlSlug(o.name) + '.stl').join();
  ok(/body-left\.stl/.test(names) && /body-right\.stl/.test(names), 'plate: нет половин корпуса');
  ok(/lid-left\.stl/.test(names) && /lid-right\.stl/.test(names), 'plate: нет половин крышки');
  ok(/insert-matrix-touch\.stl/.test(names), 'plate: нет вставки матрица + тач');
  ok(stlZipName(sc) === 'esposc-plate-combo-stl.zip', `plate: имя архива ${stlZipName(sc)}`);

  const fs = buildScene('plateFrame', 'dac', 'combo'), fp = printModel(fs);
  check(readZip(makeStlZip(fs)), fp, 'plateFrame');
  const fn = fp.objects.map(o => stlSlug(o.name) + '.stl').join();
  ok(!/-(left|right)\.stl/.test(fn), 'plateFrame: деталь всё ещё разрезана');
  ok(/frame\.stl/.test(fn), 'plateFrame: нет каркаса');
  ok(/rear-panel\.stl/.test(fn), 'plateFrame: нет задней панели');
  ok(/post-1\.stl/.test(fn) && /post-4\.stl/.test(fn), 'plateFrame: нет стоек');

  for (const form of Object.keys(FORMS)) {
    const s = buildScene(form, 'dac', 'combo');
    for (const o of printModel(s).objects) ok(/^[0-9]{2}-[a-z0-9-]+\.stl$/.test(stlName(o.name, 0)), `${form}: слаг «${o.name}» не годится`);
    ok(/-stl\.zip$/.test(stlZipName(s)), `${form}: имя архива ${stlZipName(s)}`);
  }
  return bad;
}
