// Проверка шаблона 1:1 из enclosure3d.html. Запуск: открыть страницу в Chrome и выполнить эту функцию
// (chrome-devtools evaluate_script с sourcePath). Возвращает список провалов, пустой - всё хорошо.
() => {
  const bad = [];
  const ok = (c, m) => { if (!c) bad.push(m); };
  const near = (a, b, e = .05) => Math.abs(a - b) <= e;
  if (typeof templateSheets !== 'function') return ['templateSheets нет'];

  const sc = buildScene('plate', 'dac', 'combo');
  const sh = templateSheets(sc);
  const by = n => sh.find(s => s.name === n);
  for (const n of ['Дно', 'Крышка', 'Задняя стенка', 'Передняя стенка', 'Левая стенка', 'Правая стенка'])
    ok(by(n), `нет листа ${n}`);
  ok(!sh.some(s => ['Угол', 'Стойки крышки', 'Ножки'].includes(s.name)), 'лишние детали в шаблоне');

  const lid = by('Крышка');
  if (lid) {
    ok(near(lid.w, 165) && near(lid.h, 119), `крышка ${lid.w} x ${lid.h}, ждали 165 x 119`);
    ok(near(lid.thick, 2.5), `толщина крышки ${lid.thick}`);
    ok(lid.through.length >= 1 + 4 + 4, 'у крышки мало сквозных вырезов (окно, 4 винта, 4 энкодера)');
  }
  const rear = by('Задняя стенка');
  if (rear) {
    const win = rear.through.filter(h => near(h.bw, 9.4) && near(h.bh, 3.8));
    const pock = rear.pockets.filter(h => near(h.bw, 12.8) && near(h.bh, 7.2));
    ok(win.length >= 1, 'на задней стенке нет сквозного окна USB-C 9.4 x 3.8');
    ok(pock.length >= 1, 'на задней стенке нет кармана 12.8 x 7.2');
    ok(!rear.through.some(h => near(h.bw, 12.8)), 'карман USB-C попал в сквозные');
    // вид снаружи: сзади правый край корпуса (x = 143, разъём 5V) виден слева
    const pwr = win.find(h => near(h.cx, sc.X - 143, .1));
    ok(pwr, `5V не на ${sc.X - 143} от левого края задней стенки снаружи: ${win.map(h => h.cx.toFixed(1))}`);
  }
  const floor = by('Дно');
  if (floor) ok(floor.marks.length >= 4, 'на дне не отмечены стойки');

  const html = templateHTML(sc);
  ok(/width="190mm"/.test(html) && /height="277mm"/.test(html), 'листы не в миллиметрах A4');
  ok(/100 мм/.test(html), 'нет контрольной линейки 100 мм');
  ok((html.match(/<svg/g) || []).length >= 2, 'всё на одном листе: ждали несколько страниц');

  if (!FORMS.plateFrame) bad.push('нет варианта plateFrame');
  else {
    const fs = buildScene('plateFrame', 'dac', 'combo'), ft = templateSheets(fs), fb = n => ft.find(s => s.name === n);
    ok(/171 x 125/.test(fs.dims), `каркас: габарит ${fs.dims}, ждали 171 x 125`);
    for (const k of ['zf', 'uaX', 'dacX', 'pwrRound', 'usbPocket']) ok(FORMS.plateFrame[k] === FORMS.plateTall[k], `каркас: ${k} не совпадает с Плитой↑`);
    ok(FORMS.plateFrame.pwrZ < FORMS.plateTall.pwrZ, 'каркас: вход 5V не опущен под KCD11');
    ok(FRAME.SKIN === 3 && near(FRAME.SKIN + 2 * FRAME.CLEAR, 3.6), 'паз не 3.6 под лист 3 мм');
    ok(fb('Нижний каркас') && fb('Задняя панель') && fb('Крышка'), 'каркас: нет нижней рамки, задней или верхней панели');
    const fr = fs.parts.find(p => p.name === 'Нижний каркас');
    const fl = fs.parts.find(p => p.name === 'Крышка');
    ok(fr && fr.geos.get(MAT.shell).rec.filter(r => near(r.d, FRAME.DEPTH)).length === 8, 'в нижнем каркасе нет восьми обрезанных у стоек направляющих');
    ok(fl && fl.geos.get(MAT.lid).rec.filter(r => near(r.d, FRAME.DEPTH)).length === 8, 'в верхней панели нет восьми направляющих пазов');
    ok(fr && fr.geos.get(MAT.shell).rec.some(r => near(r.d, 1.5)), 'в нижнем каркасе нет тонкой перемычки дна 1.5 мм');
    const fsSheet = fb('Нижний каркас');
    ok(fsSheet && !fsSheet.through.some(h => h.bw > 140 && h.bh > 95), 'каркас: дно всё ещё сквозное');
    ok(fsSheet && fsSheet.pockets.some(h => h.bw > 140 && h.bh > 95), 'каркас: вырез дна не перекрыт тонкой перемычкой');
    const rearF = fb('Задняя панель');
    ok(rearF && near(rearF.w, 165) && near(rearF.h, 38) && near(rearF.thick, 2.5), 'каркас: неверная задняя панель');
    ok(rearF && rearF.through.length === 5, `каркас: на задней панели ${rearF?.through.length} отверстий вместо пяти`);
    const swHole = rearF && rearF.through.find(h => near(h.round, 12.2));
    const pwrHole = rearF && rearF.through.find(h => near(h.round, 11.5));
    ok(swHole, 'каркас: нет круглого отверстия KCD11 ⌀12.2');
    ok(swHole && pwrHole && near(swHole.cx, pwrHole.cx, .1) && swHole.cy > pwrHole.cy + 12,
      `каркас: KCD11 не над входом 5V (${swHole?.cx.toFixed(1)}, ${swHole?.cy.toFixed(1)})`);
    const sw = fs.parts.find(p => p.name === 'Кнопка включения KCD11');
    const swGeo = sw && sw.geos.get(MAT.dark);
    let swY = 1e9;
    if (swGeo) for (let i = 1; i < swGeo.d.length; i += 8) swY = Math.min(swY, swGeo.d[i]);
    ok(swGeo && swY < -2.6, 'каркас: у KCD11 нет клавиши-коромысла, торчащей из кольца');
    // задние направляющие не должны пересекать колонку 5V/KCD11: нужен вырез под фланцы
    const guideAt = (part, x) => {
      if (!part) return false;
      for (const g of part.geos.values()) for (const r of g.rec || []) {
        if (!near(r.d, FRAME.DEPTH)) continue;
        const wx = r.outer.map(([a, b]) => r.F.o[0] + a * r.F.u[0] + b * r.F.v[0]);
        const wy = r.outer.map(([a, b]) => r.F.o[1] + a * r.F.u[1] + b * r.F.v[1]);
        if (Math.max(...wy) > 10) continue;
        if (x > Math.min(...wx) + .01 && x < Math.max(...wx) - .01) return true;
      }
      return false;
    };
    ok(!guideAt(fr, 143) && !guideAt(fl, 143), 'каркас: направляющие перекрывают 5V/KCD11, нужны вырезы');
    const com = rearF && rearF.through.find(h => near(h.bw, 9.4) && near(h.bh, 3.8) && near(h.cx, fs.X + 2.5 - 96, .1));
    ok(com, 'каркас: COM не перенесён на заднюю панель');
    ok(fs.parts.some(p => p.name === 'Удлинитель COM USB-C'), 'каркас: нет внутреннего удлинителя COM');
    ok(!fs.parts.some(p => p.name === 'Правая стенка'), 'каркас: осталась печатная правая стенка');
    for (const [n, w] of [['Стенка из листа — левая', 114], ['Стенка из листа — правая', 114], ['Стенка из листа — передняя', 159]]) {
      const s = fb(n);
      ok(s && near(s.w, w) && near(s.h, 38) && near(s.thick, 3), `${n}: ${s ? `${s.w} x ${s.h} x ${s.thick}` : 'нет листа'}`);
    }
    const rightF = fb('Стенка из листа — правая');
    ok(rightF && rightF.pockets.some(h => near(h.bw, 9.6) && near(h.bh, 4.2)), 'каркас: нет кармана USB OTG из Плиты↑');
    const posts = fs.parts.filter(p => p.name.startsWith('Стойка '));
    ok(posts.length === 4, `каркас: ${posts.length} полноразмерных стоек вместо четырёх`);
    ok(!fs.parts.some(p => p.name.startsWith('Уголок ')), 'каркас: остались старые уголки');
    const wallMin = s => {
      let m = 1e9;
      for (const h of s.through) {
        if (!h.round) continue;
        for (let i = 0; i < s.outline.length; i++) {
          const [ax, ay] = s.outline[i], [bx, by] = s.outline[(i + 1) % s.outline.length];
          const dx = bx - ax, dy = by - ay, L = dx * dx + dy * dy || 1;
          const t = Math.max(0, Math.min(1, ((h.cx - ax) * dx + (h.cy - ay) * dy) / L));
          m = Math.min(m, Math.hypot(h.cx - ax - t * dx, h.cy - ay - t * dy) - h.round / 2);
        }
      }
      return m;
    };
    for (const p of posts) {
      const rec = p.geos.get(MAT.shell)?.rec || [];
      ok(rec.length === 1 && near(rec[0].d, fs.H) && rec[0].outer.length === 8, `${p.name}: нет C-образной стойки на всю высоту ${fs.H}`);
      const s = fb(p.name), hs = s ? s.through.filter(h => h.round) : [];
      ok(hs.length === 1, `${p.name}: ${hs.length} отверстий вместо одного M3`);
      if (s) {
        const w = wallMin(s);
        ok(w >= 1.2, `${p.name}: стенка ${w.toFixed(2)} мм у отверстий, нужно не меньше 1.2`);
      }
    }
    const frameSheet = fb('Нижний каркас');
    ok(frameSheet && frameSheet.through.filter(h => near(h.round, 3.4)).length === 4, 'каркас: нет четырёх сквозных отверстий M3 под стойки');
    ok(frameSheet && !frameSheet.through.some(h => near(h.round, 3)), 'каркас: остались отверстия под направляющие штифты');
    const lidSheet = fb('Крышка');
    ok(lidSheet && lidSheet.through.filter(h => near(h.round, 3.4)).length === 4, 'каркас: крышка не крепится четырьмя винтами к полноразмерным стойкам');
  }
  for (const f of ['plateTall', 'plateFrame', 'wedge', 'wedgeTall', 'pult', 'pultLid', 'cube', 'box']) {
    try { const t = templateSheets(buildScene(f, 'dac', 'combo')); ok(t.length >= 4, `${f}: ${t.length} листов`); }
    catch (e) { bad.push(`${f}: ${e.message}`); }
  }
  return bad;
}
