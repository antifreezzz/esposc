// Проверка экспорта 3MF для печати из enclosure3d.html. Запуск как у enclosure3d_check.js: открыть страницу в Chrome
// и выполнить эту функцию (chrome-devtools evaluate_script с sourcePath). Возвращает список провалов, пустой - всё хорошо.
() => {
  const bad = [];
  const ok = (c, m) => { if (!c) bad.push(m); };
  const near = (a, b, e = .05) => Math.abs(a - b) <= e;
  if (typeof printModel !== 'function' || typeof make3mf !== 'function' || typeof crc32 !== 'function')
    return ['printModel, make3mf или crc32 нет'];

  const bb = o => {
    const mn = [1e9, 1e9, 1e9], mx = [-1e9, -1e9, -1e9];
    for (const v of o.verts) for (let k = 0; k < 3; k++) { mn[k] = Math.min(mn[k], v[k]); mx[k] = Math.max(mx[k], v[k]); }
    return { mn, mx, d: [0, 1, 2].map(k => mx[k] - mn[k]) };
  };
  // замкнутость и согласованный обход: каждое ребро a->b встречается столько же раз, сколько b->a
  const unbalanced = o => {
    const m = new Map(); let n = 0;
    for (const [a, b, c] of o.tris) for (const [p, q] of [[a, b], [b, c], [c, a]]) m.set(p + ',' + q, (m.get(p + ',' + q) || 0) + 1);
    for (const [k, c] of m) { const [p, q] = k.split(','); if ((m.get(q + ',' + p) || 0) !== c) n++; }
    return n;
  };
  // объём со знаком: > 0, если нормали наружу
  const vol = o => o.tris.reduce((s, [a, b, c]) => {
    const [p, q, r] = [o.verts[a], o.verts[b], o.verts[c]];
    return s + (p[0] * (q[1] * r[2] - q[2] * r[1]) - p[1] * (q[0] * r[2] - q[2] * r[0]) + p[2] * (q[0] * r[1] - q[1] * r[0])) / 6;
  }, 0);
  // площадь граней на столе (z = 0), смотрящих вниз, и верхних (z = max), смотрящих вверх
  const flatArea = (o, top) => {
    const z = top ? bb(o).mx[2] : 0;
    return o.tris.reduce((s, [a, b, c]) => {
      const [p, q, r] = [o.verts[a], o.verts[b], o.verts[c]];
      if (![p, q, r].every(v => Math.abs(v[2] - z) < .01)) return s;
      const cz = (q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0]);
      return (top ? cz > 0 : cz < 0) ? s + Math.abs(cz) / 2 : s;
    }, 0);
  };
  // лицом вниз: наружная плоскость сплошная, внутри бортики, поэтому на столе площади больше, чем сверху
  const faceDown = o => flatArea(o, false) > flatArea(o, true);
  const common = (pm, f) => {
    ok(pm.objects.length >= 2, `${f}: ${pm.objects.length} объектов`);
    for (const o of pm.objects) {
      const b = bb(o), u = unbalanced(o), v = vol(o);
      ok(near(b.mn[2], 0, .01), `${f}/${o.name}: низ на ${b.mn[2].toFixed(2)}, не на столе`);
      ok(u === 0, `${f}/${o.name}: ${u} несогласованных рёбер`);
      ok(v > 0, `${f}/${o.name}: объём ${v.toFixed(0)}, нормали внутрь`);
    }
    // детали не налезают друг на друга на столе
    const bs = pm.objects.map(bb);
    for (let i = 0; i < bs.length; i++) for (let j = i + 1; j < bs.length; j++) {
      const a = bs[i], c = bs[j];
      ok(a.mx[0] <= c.mn[0] || c.mx[0] <= a.mn[0] || a.mx[1] <= c.mn[1] || c.mx[1] <= a.mn[1],
        `${f}: ${pm.objects[i].name} и ${pm.objects[j].name} налезают`);
    }
  };

  const sc = buildScene('plate', 'dac', 'combo');
  const pm = printModel(sc);
  common(pm, 'plate');
  const by = n => pm.objects.find(o => o.name === n);
  const splitNames = ['Вставка: матрица 4x4 + тач', 'Корпус — левая половина', 'Корпус — правая половина', 'Крышка — левая половина', 'Крышка — правая половина'];
  ok(pm.objects.map(o => o.name).sort().join() === splitNames.sort().join(), `plate: объекты ${pm.objects.map(o => o.name)}`);
  ok(GP.R === 2, `радиус рамки Guition ${GP.R}, ждали 2`);
  ok(near((FORMS.plate.uaX - 9) - (FORMS.plate.dacX + 19), 13), 'ЦАП не сдвинут на 10 мм от USB-A');
  const stands = sc.parts.find(p => p.name === 'Подставки USB и ЦАП');
  ok(stands && stands.geos.get(MAT.shell).rec.length === 8, 'под USB-A и ЦАП нет восьми печатных опор');
  const tubs = pm.objects.filter(o => o.name.startsWith('Корпус —'));
  for (const tub of tubs) {
    const b = bb(tub);
    ok(near(b.d[0], 82.5) && near(b.d[1], 119), `${tub.name}: ${b.d[0].toFixed(2)} x ${b.d[1].toFixed(2)}, ждали 82.5 x 119`);
  }
  const tub = by('Корпус — правая половина');
  if (tub) {
    const b = bb(tub);
    // правый мир без зеркала: задняя стенка сзади (большой y), разъём 5V в местных 63 мм от края половины
    const atRear = x => tub.verts.some(v => v[1] > b.mx[1] - .01 && Math.abs(v[0] - b.mn[0] - x) <= 6.5 && v[2] > .5);
    ok(atRear(63), 'на задней стенке нет кармана 5V справа: модель зеркальна');
  }
  const lids = pm.objects.filter(o => o.name.startsWith('Крышка —'));
  for (const lid of lids) {
    const b = bb(lid);
    ok(near(b.d[0], 82.5) && near(b.d[1], 119), `${lid.name}: ${b.d[0].toFixed(2)} x ${b.d[1].toFixed(2)}`);
    ok(b.d[2] < 10, `${lid.name}: высота ${b.d[2].toFixed(1)}, не лежит плашмя`);
    ok(flatArea(lid) + .05 >= flatArea(lid, true), `${lid.name}: не лицом вниз`);
  }

  if (!FORMS.plateFrame) bad.push('plateFrame: вариант не добавлен');
  else {
    const fs = buildScene('plateFrame', 'dac', 'combo'), fp = printModel(fs);
    common(fp, 'plateFrame');
    const frameNames = ['Вставка: матрица 4x4 + тач', 'Каркас', 'Задняя панель', 'Крышка', 'Стойка 1', 'Стойка 2', 'Стойка 3', 'Стойка 4'];
    ok(fp.objects.map(o => o.name).sort().join() === frameNames.sort().join(), `plateFrame: объекты ${fp.objects.map(o => o.name)}`);
    ok(!fp.objects.some(o => /половина/.test(o.name)), 'plateFrame: панели всё ещё разрезаны');
    ok(!fp.objects.some(o => /лист/i.test(o.name)), 'plateFrame: листовые стенки попали в 3MF');
    for (const o of fp.objects.filter(o => o.name === 'Каркас' || o.name === 'Крышка')) {
      const b = bb(o);
      ok(near(b.d[0], 171) && near(b.d[1], 125), `${o.name}: ${b.d[0].toFixed(2)} x ${b.d[1].toFixed(2)}, ждали 171 x 125`);
      if (o.name === 'Крышка') {
        ok(b.d[2] < 10, `${o.name}: высота ${b.d[2].toFixed(1)}, не лежит плашмя`);
        ok(faceDown(o), `${o.name}: не лицом вниз`);
      }
    }
    for (const o of fp.objects.filter(o => o.name.startsWith('Стойка '))) {
      const d = bb(o).d.slice().sort((a, b) => a - b);
      ok(near(d[0], 9) && near(d[1], 9) && near(d[2], fs.H), `${o.name}: размеры ${d.map(v => v.toFixed(1))}, ждали 9 x 9 x ${fs.H}`);
    }
    const rearF = fp.objects.find(o => o.name === 'Задняя панель');
    if (rearF) {
      const d = bb(rearF).d.slice().sort((a, b) => a - b);
      ok(near(d[0], 2.5) && near(d[1], 38) && near(d[2], 165), `Задняя панель: размеры ${d.map(v => v.toFixed(1))}`);
    }
  }

  for (const pf of ['pult', 'pultLid']) {
    const thick = pf === 'pultLid', ps = buildScene(pf, 'dac', 'blank'), pp = printModel(ps);
    common(pp, pf);
    ok(FORMS[pf].zf === (thick ? 29 : 44), `${pf}: неверная высота нижнего корпуса`);
    ok(near(ps.H, thick ? 59.46 : 74.46), `${pf}: стенки изменили высоту`);
    ok(!thick || FORMS[pf].lidT === 17.5, 'pultLid: крышка не утолщена на 15 мм');
    ok(near((FORMS[pf].uaX - 9) - (9 + 19), 15), `${pf}: USB-A не отодвинут на 10 мм от ЦАП`);
    const pstands = ps.parts.find(p => p.name === 'Подставки USB и ЦАП');
    ok(pstands && pstands.geos.get(MAT.shell).rec.length === 8 && pstands.geos.get(MAT.shell).rec.every(r => near(r.d, 5)),
      `${pf}: нет восьми печатных опор высотой 5`);
    const plidPart = ps.parts.find(p => p.name === 'Наклонная крышка');
    ok(plidPart && plidPart.geos.get(MAT.lid).rec.some(r => near(r.d, 12) && r.holes.length === 1), `${pf}: нет опорной рамки Guition глубиной 12`);
    const pan = ps.parts.find(p => p.name === 'Панель Guition 4848S040');
    let panY0 = 1e9, panY1 = -1e9;
    for (const g of pan.geos.values()) for (let i = 0; i < g.d.length; i += 8) { panY0 = Math.min(panY0, g.d[i + 1]); panY1 = Math.max(panY1, g.d[i + 1]); }
    ok(panY0 >= 0, `${pf}: корпус панели входит в заднюю стенку, y=${panY0.toFixed(2)}`);
    ok(panY1 <= ps.Y + 2.5 + .01, `${pf}: панель выступает за переднюю стенку, y=${panY1.toFixed(2)}`);
    ok(pp.objects.length === 4, `${pf}: ${pp.objects.length} объектов вместо четырёх половин`);
    for (const o of pp.objects) {
      const b = bb(o);
      ok(near(b.d[0], 57.5) && near(b.d[1], o.name.startsWith('Корпус') ? 91 : 96.84), `${o.name}: неверные размеры половины`);
      if (o.name.startsWith('Наклонная крышка')) {
        ok(near(b.d[2], thick ? 29.5 : 14.5), `${o.name}: высота ${b.d[2].toFixed(1)}, крышка не лежит лицом вниз`);
        ok(faceDown(o), `${o.name}: не лицом вниз`);
      }
    }
  }

  const wl = printModel(buildScene('wedge', 'dac', 'blank'));
  common(wl, 'wedge');
  const wlid = wl.objects.find(o => o.name === 'Наклонная крышка');
  ok(wlid, 'wedge: нет наклонной крышки');
  if (wlid) {
    ok(bb(wlid).d[2] < 10, `наклонная крышка высотой ${bb(wlid).d[2].toFixed(1)}: не уложена плашмя`);
    ok(faceDown(wlid), 'наклонная крышка не лицом вниз');
  }

  for (const [tf, base, lidName] of [['plateTall', 'plate', 'Крышка'], ['wedgeTall', 'wedge', 'Наклонная крышка']]) {
    ok(FORMS[tf].zf === FORMS[base].zf + 20, `${tf}: zf не выше на 20 мм`);
    ok(near(FORMS[tf].dacX, 33.5), `${tf}: dacX не 33.5 (гнездо 3.5 не по центру панели)`);
    ok(FORMS[tf].uaX === FORMS[base].uaX - 10, `${tf}: uaX не левее на 10 мм`);
    ok(near(FORMS[tf].pwrRound, 11.5), `${tf}: pwrRound не 11.5`);
    ok(near(FORMS[tf].usbPocket, 1.6), `${tf}: usbPocket не 1.6`);
    for (const ins of ['blank', 'combo']) {
      const wSc = buildScene(base, 'dac', ins), wPm = printModel(wSc);
      const wtSc = buildScene(tf, 'dac', ins), wt = printModel(wtSc);
      common(wt, `${tf}/${ins}`);
      ok(wt.objects.length === 3, `${tf}/${ins}: ${wt.objects.length} объектов вместо трёх цельных`);
      const wBody = wPm.objects.find(o => o.name === 'Корпус');
      const wtBody = wt.objects.find(o => o.name === 'Корпус');
      ok(wtBody, `${tf}/${ins}: нет цельного корпуса`);
      if (wtBody) {
        const b = bb(wtBody);
        ok(near(b.d[0], 165) && near(b.d[1], 119), `${tf}/${ins}: корпус ${b.d[0].toFixed(2)} x ${b.d[1].toFixed(2)}`);
        const expH = tf === 'wedgeTall' && wBody ? bb(wBody).d[2] + 20 : wtSc.H + 2.5;
        ok(near(b.d[2], expH), `${tf}/${ins}: высота корпуса ${b.d[2].toFixed(2)}, ждали ${expH.toFixed(2)}`);
      }
      const wtLid = wt.objects.find(o => o.name === lidName);
      ok(wtLid, `${tf}/${ins}: нет ${lidName}`);
      if (wtLid) {
        ok(bb(wtLid).d[2] < 10, `${tf}/${ins}: ${lidName} высотой ${bb(wtLid).d[2].toFixed(1)}`);
        ok(faceDown(wtLid), `${tf}/${ins}: ${lidName} не лицом вниз`);
      }
      const sheets = templateSheets(wtSc);
      const rear = sheets.find(s => s.name === 'Задняя стенка');
      const outHole = rear && rear.through.find(h => near(h.round, 6.2));
      const bspHole = rear && rear.through.find(h => near(h.bw, 13.8) && near(h.bh, 6.4));
      const pwrHole = rear && rear.through.find(h => near(h.round, 11.5));
      ok(outHole && near(outHole.cx, wtSc.X - (33.5 + 9.5), .1), `${tf}/${ins}: OUT 3.5 не по центру панели`);
      ok(bspHole && near(bspHole.cx, wtSc.X - 114, .1), `${tf}/${ins}: BSP USB-A не сдвинут на 10 мм влево`);
      ok(pwrHole && near(pwrHole.cx, wtSc.X - 143, .1) && near(pwrHole.cy, 12, .1), `${tf}/${ins}: нет круглого M11 ⌀11.5 под 5V`);
      const right = sheets.find(s => s.name === 'Правая стенка');
      ok(right && right.through.length === 1 && near(right.through[0].bw, 9.4) && near(right.through[0].bh, 3.8),
        `${tf}/${ins}: в правой стенке должно быть только сквозное окно COM`);
      ok(right && right.pockets.some(h => near(h.bw, 12.8) && near(h.bh, 7.2)), `${tf}/${ins}: нет кармана COM`);
      ok(right && right.pockets.some(h => near(h.bw, 9.6) && near(h.bh, 4.2)), `${tf}/${ins}: нет внутреннего кармана USB OTG`);
      const dacPart = wtSc.parts.find(p => p.name === 'ЦАП PCM5102A (модуль GY)');
      const panPart = wtSc.parts.find(p => p.name === 'Панель Guition 4848S040');
      let dacX0 = 1e9, dacX1 = -1e9, dacZ1 = -1e9, panZ0 = 1e9;
      for (const g of dacPart.geos.values()) for (let i = 0; i < g.d.length; i += 8) {
        dacX0 = Math.min(dacX0, g.d[i]); dacX1 = Math.max(dacX1, g.d[i]); dacZ1 = Math.max(dacZ1, g.d[i + 2]);
      }
      for (const g of panPart.geos.values()) for (let i = 0; i < g.d.length; i += 8) panZ0 = Math.min(panZ0, g.d[i + 2]);
      ok(near(dacX0, 33.5) && near(dacX1, 52.5), `${tf}/${ins}: ЦАП по x=[${dacX0.toFixed(1)}..${dacX1.toFixed(1)}], ждали [33.5..52.5]`);
      ok(panZ0 > dacZ1 + (tf === 'plateTall' ? 5 : 10), `${tf}/${ins}: зазор панель–ЦАП ${(panZ0 - dacZ1).toFixed(1)} мм`);
      const rib = wtSc.parts.find(p => p.rebuild);
      rib.rebuild([0, 0, 0]);
      let minWireZ = 1e9;
      for (const [m, g] of rib.geos) {
        if (['w_orange', 'w_violet', 'w_grey', 'w_brown'].includes(m.name)) continue;
        for (let i = 0; i < g.d.length; i += 8) minWireZ = Math.min(minWireZ, g.d[i + 2]);
      }
      ok(minWireZ >= 0, `${tf}/${ins}: провода панели/энкодеров проваливаются под дно (z=${minWireZ.toFixed(2)})`);
    }
  }
  for (const f of ['cube', 'box']) {
    try { common(printModel(buildScene(f, 'dac', 'blank')), f); } catch (e) { bad.push(`${f}: ${e.message}`); }
  }
  const cube = printModel(buildScene('cube', 'dac', 'blank'));
  ok(cube.objects.some(o => o.name === 'Рамка-переходник'), 'cube: рамка не отдельным объектом');

  ok(crc32(new TextEncoder().encode('123456789')) === 0xCBF43926, 'crc32 неверный');
  const z = make3mf(sc), txt = new TextDecoder().decode(z);
  ok(z[0] === 0x50 && z[1] === 0x4B, '3mf не zip');
  for (const s of ['[Content_Types].xml', '_rels/.rels', '3D/3dmodel.model', 'unit="millimeter"', 'name="Корпус — левая половина"'])
    ok(txt.includes(s), `в 3mf нет ${s}`);
  return bad;
}
