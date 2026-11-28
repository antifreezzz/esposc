"""Build the two esposc FreeCAD assemblies with FreeCAD's Python module and Node.js."""
import argparse
import json
import math
from pathlib import Path
import subprocess

import FreeCAD as App
import Part

V = App.Vector
TOL = 1e-6
HERE = Path(__file__).resolve().parent


def box(x0, x1, y0, y1, z0, z1):
    return Part.makeBox(x1 - x0, y1 - y0, z1 - z0, V(x0, y0, z0))


def cylinder(x, y, z0, z1, radius):
    return Part.makeCylinder(radius, z1 - z0, V(x, y, z0))


def union(shapes):
    return shapes[0].fuse(shapes[1:]).removeSplitter() if len(shapes) > 1 else shapes[0]


def center_of_circle(a, b, c):
    bx, by = b[0] - a[0], b[1] - a[1]
    cx, cy = c[0] - a[0], c[1] - a[1]
    det = 2 * (bx * cy - by * cx)
    if abs(det) < TOL:
        return None
    bb, cc = bx * bx + by * by, cx * cx + cy * cy
    return a[0] + (bb * cy - cc * by) / det, a[1] + (bx * cc - cx * bb) / det


def profile_wire(points, frame):
    origin, u, v, w = (V(*frame[key]) for key in ('o', 'u', 'v', 'w'))

    def world(point):
        return origin + u * point[0] + v * point[1]

    def on_circle(point, center, radius):
        return abs(math.dist(point, center) - radius) < TOL

    if len(points) >= 12:
        center = center_of_circle(*points[:3])
        if center:
            radius = math.dist(points[0], center)
            if all(on_circle(point, center, radius) for point in points):
                return Part.Wire([Part.makeCircle(radius, world(center), w)])

    edges = []
    loop = [*points, points[0]]
    i = 0
    while i < len(points):
        j = i + 1
        # The browser samples each fillet at a regular angle. Use the generating
        # circle for those runs and preserve straight lines between them.
        if i + 3 < len(loop):
            center = center_of_circle(*loop[i:i + 3])
            if center:
                radius = math.dist(loop[i], center)
                step = math.dist(loop[i], loop[i + 1])
                k = i + 2
                while (k < len(loop) and on_circle(loop[k], center, radius)
                       and abs(math.dist(loop[k - 1], loop[k]) - step) < TOL):
                    k += 1
                if k >= i + 4 and k - 1 < len(points):
                    j = k - 1
        if j > i + 1:
            edges.append(Part.Arc(world(loop[i]), world(loop[(i + j) // 2]), world(loop[j])).toShape())
        else:
            edges.append(Part.makeLine(world(loop[i]), world(loop[j])))
        i = j
    return Part.Wire(edges)


def prism(layer):
    frame = layer['F']
    direction = V(*frame['w']) * layer['d']
    outer = Part.Face(profile_wire(layer['outer'], frame)).extrude(direction)
    if layer['holes']:
        holes = [Part.Face(profile_wire(hole, frame)).extrude(direction) for hole in layer['holes']]
        outer = outer.cut(holes)
    return outer.removeSplitter()


def rounded_rect(x0, x1, y0, y1, radius):
    points = []
    for x, y, start in [(x1 - radius, y0 + radius, -90), (x1 - radius, y1 - radius, 0),
                        (x0 + radius, y1 - radius, 90), (x0 + radius, y0 + radius, 180)]:
        points.extend((x + radius * math.cos(math.radians(start + i * 15)),
                       y + radius * math.sin(math.radians(start + i * 15))) for i in range(7))
    return points


def clearance(name, first, second):
    overlap = first.common(second)
    if overlap.Volume > 1e-5:
        bounds = ', '.join(str(s.BoundBox) for s in overlap.Solids)
        raise ValueError(f'{name}: interference of {overlap.Volume:.4f} mm³ ({bounds})')


def contact_area(first, second, z):
    def horizontal_faces(shape):
        return [face for face in shape.Faces
                if abs(face.BoundBox.ZMin - z) < TOL and abs(face.BoundBox.ZMax - z) < TOL]

    return sum(a.common(b).Area for a in horizontal_faces(first) for b in horizontal_faces(second))


def solid(name, shape):
    if shape.isNull() or len(shape.Solids) != 1 or not shape.isValid():
        raise ValueError(f'{name}: expected one valid solid, got {len(shape.Solids)}')
    return shape


MATERIAL = {
    'shell': (0.25, 0.28, 0.33), 'lid': (0.36, 0.40, 0.46), 'foam': (0.84, 0.81, 0.71),
    'brass': (0.71, 0.52, 0.24), 'screw': (0.39, 0.40, 0.44), 'rubber': (0.18, 0.18, 0.20),
    'clip': (0.91, 0.56, 0.20), 'glass': (0.08, 0.11, 0.14), 'guiPcb': (0.65, 0.45, 0.18),
    'perf': (0.30, 0.45, 0.30), 'dacPcb': (0.50, 0.31, 0.58), 'greenPcb': (0.32, 0.55, 0.35),
    'steel': (0.68, 0.71, 0.76), 'hubPcb': (0.20, 0.36, 0.60),
}

# The reference scene uses +Y toward the front. Mirror into a right-handed
# assembly with the front toward -Y, as the browser does for its print export.
FRONT_NORMAL = V(0, 1, 0)
DISPLAY_X, DISPLAY_Y = 2.8, 2.15
DISPLAY_CLEARANCE = 0.30
ENCODER_SHIFT = 2.6


def feature(doc, group, name, label, shape, material):
    obj = doc.addObject('Part::Feature', name)
    group.addObject(obj)
    obj.Label = label
    obj.Shape = shape.mirror(V(), FRONT_NORMAL)
    if App.GuiUp:
        obj.ViewObject.ShapeColor = MATERIAL.get(material, (0.23, 0.25, 0.30))
        obj.ViewObject.DisplayMode = 'Flat Lines'
        obj.ViewObject.LineColor = (0.14, 0.16, 0.19)
    return obj


def m2_screw(x, y, underside, length):
    # Simplified fastener with an M2 minor-diameter shank to leave the pilot bore visible.
    return union([cylinder(x, y, underside - length, underside, 0.8),
                  cylinder(x, y, underside, underside + 1.3, 1.8)])


def build_display_mount(lid, panel, panel_size, lid_top):
    edge_x, edge_y = DISPLAY_X, DISPLAY_Y
    old_front = next(shape for mat, shape in panel if mat == 'glass').BoundBox
    old_socket = [shape.BoundBox for mat, shape in panel if mat == 'header']
    old_socket_bottom = min(bounds.ZMin for bounds in old_socket)
    rise = max(0, 3.0 - old_socket_bottom)
    delta = V(edge_x - old_front.XMin, edge_y - old_front.YMin, rise)
    for _, shape in panel:
        shape.translate(delta)
    face = old_front.ZMax + rise
    housing_shape = next(shape for mat, shape in panel if mat == 'panelShell')
    seat = housing_shape.BoundBox.ZMin
    pad_top = face + 0.5
    # Put the height of the stand-off into the removable clip. The outer
    # face of the lid stays flat for printing and the M2 pilot is blind.
    thread_depth = 2.0
    anchor_height = pad_top - lid_top
    screw_length = next(length for length in (5, 6, 8, 10, 12, 14, 16)
                        if length >= anchor_height + 1.8 + thread_depth)
    screw_head_seat = lid_top + screw_length - thread_depth
    opening_side = DISPLAY_CLEARANCE
    right = edge_x + panel_size
    cover_skin = lid[0].BoundBox.ZMin

    if seat >= cover_skin - 0.5:
        raise ValueError('Display feet have insufficient depth below the cover')

    legs, bores, keepers, pads, screws = [], [], [], [], []
    for left in (True, False):
        edge = edge_x if left else right
        sign = -1 if left else 1
        axis = edge + sign * 2.4
        for y in (edge_y + 19, edge_y + 66):
            # A lower leg is inset from the wall. Its toe reaches under only the
            # outer 1.45 mm of the plastic shell, leaving the PCB and socket open.
            x0, x1 = (0.65, edge - opening_side) if left else (edge + opening_side, axis + 1.9)
            leg = box(x0, x1, y - 3.5, y + 3.5, seat - 2.2, lid_top)
            a, b = sorted((edge - sign * 1.45, x0 if left else x1))
            toe = box(a, b, y - 3.5, y + 3.5, seat - 2.2, seat)
            legs.extend((leg, toe))
            bores.append(cylinder(axis, y, lid_top - 2.30, lid_top + 0.1, 0.825))

            a, b = sorted((axis + sign * 2.1, edge - sign * 1.45))
            beam = box(a, b, y - 3.5, y + 3.5, pad_top, screw_head_seat)
            boss = cylinder(axis, y, lid_top, pad_top, 2.05)
            clip = union([beam, boss]).cut(cylinder(axis, y, lid_top - 0.1, screw_head_seat + 0.1, 1.15))
            keepers.append(clip)
            a, b = sorted((edge, edge - sign * 1.45))
            pads.append(box(a, b, y - 3.5, y + 3.5, face, pad_top))
            screws.append(m2_screw(axis, y, screw_head_seat, screw_length))

            if contact_area(toe, housing_shape, seat) < 8:
                raise ValueError('Display toe does not seat against the plastic housing')

    cover = solid('Крышка с опорами экрана', union(lid + legs).cut(bores).removeSplitter())
    for material, shape in panel:
        clearance(f'Экран ({material}) / крышка', shape, cover)
        for clip in keepers:
            clearance('Экран / прижим', shape, clip)
    glass = next(shape for material, shape in panel if material == 'glass')
    for pad, clip in zip(pads, keepers):
        if min(contact_area(pad, clip, pad_top), contact_area(pad, glass, face)) < 8:
            raise ValueError('Display pad lacks a contact face')
        if contact_area(clip, cover, lid_top) < 8:
            raise ValueError('Display clip does not seat against the lid')
        clearance('Прижим экрана / крышка', clip, cover)
    if old_socket_bottom + rise < 3.0 - TOL:
        raise ValueError('Insufficient wiring space under H1')
    return cover, keepers, pads, screws, screw_length, rise


def build(scene, out):
    frame = scene['form'] == 'plateFrame'
    title = 'Каркас' if frame else 'Плита 1'
    stem = 'frame' if frame else 'plate-1'
    insert_kind = scene['insert']
    lid_bottom = scene['height']
    lid_top = lid_bottom + scene['thickness']
    panel_size = scene['panel']['S']
    parts = {part['name']: part['layers'] for part in scene['parts']}
    insert_name = next(name for name in parts if name.startswith('Вставка:'))
    panel_name = 'Панель Guition 4848S040'

    # Adapt the large opening to the manufacturer's 86.5 mm envelope. Move it
    # off the chassis guides and give the left rim room for M2 fasteners.
    lid_outline = next(layer for layer in parts['Крышка'] if layer['material'] == 'lid')
    lid_x, lid_y, _ = lid_outline['F']['o']
    gap = DISPLAY_CLEARANCE
    lid_outline['holes'][0] = rounded_rect(
        DISPLAY_X - gap - lid_x, DISPLAY_X + panel_size + gap - lid_x,
        lid_y - DISPLAY_Y - panel_size - gap, lid_y - DISPLAY_Y + gap, 2.0)
    # Move the encoders off the display's front rim. Recess the interior of
    # the front wall for their PCB ends while keeping the exterior closed.
    for i in range(5, 9):
        lid_outline['holes'][i] = [(x, y - ENCODER_SHIFT) for x, y in lid_outline['holes'][i]]
    for layer in parts['Энкодеры HW-040']:
        layer['F']['o'][1] += ENCODER_SHIFT

    if frame:
        # Give the internal right-angle COM plug space between the DevKitC
        # and the side sheet. The two carrier rails follow its standoffs.
        carrier_shift = 12.0
        for layer in parts['Нижний каркас'][-2:]:
            layer['F']['o'][0] -= carrier_shift
        for name in ('Носитель (макетка)', 'ESP32-S3-DevKitC-1 N8R2', 'Стойки носителя'):
            for layer in parts[name]:
                layer['F']['o'][0] -= carrier_shift
    else:
        # The original rear boss runs through the audio jack body.
        for material in ('shell', 'brass'):
            layer = next(layer for layer in parts['Стойки крышки'] if layer['material'] == material)
            layer['F']['o'][0] += 20.9
        hole = lid_outline['holes'][1]
        lid_outline['holes'][1] = [(x + 20.9, y) for x, y in hole]

    geom = {}
    for name, layers in parts.items():
        # The low browser case has a pocket too shallow for H1. With the new
        # seat height the floor can use its original unbroken thickness.
        if name == 'Дно' and len(layers) > 1:
            layers = [{**layers[0], 'holes': []}]
        geom[name] = [(layer['material'], prism(layer)) for layer in layers
                      if not (name in ('Крышка', insert_name) and layer['material'] == 'screw')]

    def shapes(name, materials):
        return [shape for material, shape in geom[name] if material in materials]

    encoder_reliefs = []
    for shape in shapes('Энкодеры HW-040', {'hwPcb'}):
        bounds = shape.BoundBox
        encoder_reliefs.append(box(bounds.XMin - 0.25, bounds.XMax + 0.25, 112.1, bounds.YMax + 0.25,
                                   bounds.ZMin - 0.25, bounds.ZMax + 0.25))
    lid_shapes = shapes('Крышка', {'lid'})
    panel = geom[panel_name]
    cover, clips, pads, screws, display_screw_length, rise = build_display_mount(lid_shapes, panel, panel_size, lid_top)
    insert_shape = shapes(insert_name, {'lid'})[0]

    # Four cover-mounted bosses reach into the insert opening. They have actual
    # pilot bores and a seat under the insert, with clearance for the keys/PCB.
    ins = scene['insertBounds']
    insert_positions = [(ins['X0'] + 4, ins['Y0'] + 4), (ins['X1'] - 4, ins['Y0'] + 4),
                        (109, 103.8), (137, 103.8)]
    insert_add, insert_bores, insert_fasteners = [], [], []
    for x, y in insert_positions:
        # Front webs fit in the 3 mm gaps between the TTP223 modules.
        at_rear = y < 20
        web_y = ins['Y0'] - 0.6 if at_rear else ins['Y1'] + 0.6
        insert_add.append(box(x - 1.4, x + 1.4, min(y, web_y) - 1.5,
                              max(y, web_y) + 1.5, lid_bottom - 2.8, lid_bottom))
        if at_rear:
            insert_add.append(cylinder(x, y, lid_bottom - 2.8, lid_bottom, 2.05))
        insert_bores.append(cylinder(x, y, lid_bottom - 2.7, lid_bottom + 0.1, 0.825))
        insert_shape = insert_shape.cut(cylinder(x, y, lid_bottom - 0.1, lid_top + 0.1, 1.15))
        insert_fasteners.append(m2_screw(x, y, lid_top, 5))

    cover = union([cover, *insert_add]).cut(insert_bores).removeSplitter()
    if not frame:
        # Match the screen side of the cover to solid, printable bosses on the
        # bathtub wall. The middle is kept clear for the panel USB-C opening.
        body_taps = []
        side_positions = [(0.10, 32), (0.10, 78)]
        for x, y in side_positions:
            body_taps.append(cylinder(x, y, lid_bottom - 5.5, lid_bottom + 0.1, 0.825))
            cover = cover.cut(cylinder(x, y, lid_bottom - 0.1, lid_top + 0.1, 1.15))
        body_shapes = [shape for name in ('Дно', 'Стойки крышки', 'Подставки USB и ЦАП',
                       'Задняя стенка', 'Передняя стенка', 'Левая стенка', 'Правая стенка')
                       for shape in shapes(name, {'shell'})]
        body_shapes.extend(box(-1.1, 2.30, y - 2.55, y + 2.55, 0, lid_bottom) for _, y in side_positions)
        body = union(body_shapes).cut([*body_taps, *encoder_reliefs]).removeSplitter()
        body_parts = [('Bathtub', 'Цельный корпус', 'shell', body)]
        lid_screws = [m2_screw(x, y, lid_top, 7.0) for x, y in side_positions]
        mount_points = [(110.5, 4), (156, 4), (89.6, 110), (156, 110)]
        # Relieve the underside shelf where it passes the M3 chassis bosses.
        cover = cover.cut([cylinder(x, y, lid_bottom - 2.9, lid_bottom, 3.65)
                           for x, y in mount_points]).removeSplitter()
    else:
        mount_points = [(-1.4, -1.4), (161.4, -1.4), (-1.4, 115.4), (161.4, 115.4)]
        body = union(shapes('Нижний каркас', {'shell'}) + shapes('Подставки USB и ЦАП', {'shell'}))
        # Recess the inner guide for the rear electronics. The outer guide
        # also needs gaps for cable housings at OUT and BSP.
        inner_reliefs = [box(a, b, 0.25, 2.0, 1.7, 4.2)
                         for a, b in [(33.2, 52.8), (91.0, 101.0), (107.1, 120.9)]]
        outer_reliefs = [box(x - half_width, x + half_width, -4.55, -2.75, 0, 4.2)
                         for x, half_width in [(43, 5.5), (114, 8.5)]]
        body = body.cut([*inner_reliefs, *outer_reliefs]).removeSplitter()
        body_parts = [('BaseFrame', 'Нижний каркас', 'shell', body)]
        rear = union(shapes('Задняя панель', {'shell'})).common(
            box(1.9, 158.1, -3, 1, -1, lid_top))
        body_parts.append(('RearPanel', 'Задняя панель', 'shell', rear))
        for i, (x, y) in enumerate(mount_points, 1):
            name = f'Стойка {i}'
            layer = parts[name][0]
            # The source profile already carries the Ø2.5 mm through bore for
            # M3 self-tapping screws. Keep it: a blind bottom added nothing to
            # the thread and only trapped shavings.
            post = prism(layer)
            if i == 3:
                post = post.cut(encoder_reliefs[0])
            body_parts.append((f'CornerPost{i}', name, 'shell', post))
        # Rectangular blanks for sheet cutting, with 0.3 mm end clearance at the posts.
        for i, (wall, trim) in enumerate([
            ('левая', box(-3, 1, 1.9, 112.1, -1, lid_top)),
            ('правая', box(159, 163, 1.9, 112.1, -1, lid_top)),
            ('передняя', box(3.8, 156.2, 113, 118, -1, lid_top)),
        ], 1):
            name = f'Стенка из листа — {wall}'
            sheet = union(shapes(name, {'foam'})).common(trim)
            if wall == 'передняя':
                sheet = sheet.cut(encoder_reliefs)
            body_parts.append((f'Sheet{i}', name, 'foam', sheet))
        lid_screws = []
    for x, y in mount_points:
        lid_screws.append(union([cylinder(x, y, lid_top - 8, lid_top, 1.25),
                                cylinder(x, y, lid_top, lid_top + 1.6, 2.6)]))

    manufacture = [*body_parts, ('Cover', 'Крышка с опорами экрана', 'lid', cover),
                   ('Insert', insert_name, 'lid', insert_shape)]
    manufacture.extend((f'DisplayClip{i}', f'Прижим экрана {i}', 'clip', clip)
                       for i, clip in enumerate(clips, 1))
    for token, label, material, shape in manufacture:
        solid(label, shape)
    for material, shape in panel:
        for _, label, _, other in manufacture:
            clearance(f'{title}: {panel_name} ({material}) / {label}', shape, other)
    for _, label, _, other in body_parts:
        clearance(f'{title}: крышка / {label}', cover, other)
    clearance(f'{title}: вставка / крышка', cover, insert_shape)

    for i, (_, a, _, first) in enumerate(body_parts):
        for _, b, _, second in body_parts[i + 1:]:
            clearance(f'{title}: {a} / {b}', first, second)

    for name in ('Носитель (макетка)', 'ESP32-S3-DevKitC-1 N8R2', 'ЦАП PCM5102A (модуль GY)',
                 'Гнездо USB-A для BSP', 'Энкодеры HW-040', insert_name, 'Вход питания USB-C',
                 'Удлинитель COM USB-C', 'Кнопка включения KCD11'):
        for material, shape in geom.get(name, []):
            if material == 'lid':
                continue
            for _, label, _, other in manufacture[:len(body_parts) + 1]:
                if shape.BoundBox.intersect(other.BoundBox):
                    clearance(f'{title}: {name} ({material}) / {label}', shape, other)
            for panel_material, other in panel:
                if shape.BoundBox.intersect(other.BoundBox):
                    clearance(f'{title}: {name} ({material}) / экран ({panel_material})', shape, other)

    doc = App.newDocument('EsposcFrame' if frame else 'EsposcPlate')
    doc.Label = f'esposc — {title}'
    enclosure = doc.addObject('App::DocumentObjectGroup', 'Enclosure')
    enclosure.Label = 'Детали корпуса'
    hardware = doc.addObject('App::DocumentObjectGroup', 'Fasteners')
    hardware.Label = 'Крепёж и прокладки'
    electronics = doc.addObject('App::DocumentObjectGroup', 'Electronics')
    electronics.Label = 'Электроника и органы управления'
    for token, label, material, shape in manufacture:
        feature(doc, enclosure, token, label, shape, material)
    for i, shape in enumerate(pads, 1):
        feature(doc, hardware, f'Pad{i}', f'Мягкая прокладка 0,5 мм — {i}', shape, 'rubber')
    for prefix, label, items in [('DisplayScrew', f'Винт прижима M2×{display_screw_length}', screws),
                                 ('InsertScrew', 'Винт вставки M2×5', insert_fasteners),
                                 ('LidScrew', 'Винт крышки', lid_screws)]:
        for i, shape in enumerate(items, 1):
            feature(doc, hardware, f'{prefix}{i}', f'{label} — {i}', shape, 'screw')
    if frame:
        for i, (x, y) in enumerate(mount_points, 1):
            screw = union([cylinder(x, y, -2.5, 5.5, 1.25), cylinder(x, y, -4.1, -2.5, 2.6)])
            feature(doc, hardware, f'FrameScrew{i}', f'Нижний винт стойки M3 — {i}', screw, 'screw')
    for i, (label, items) in enumerate(geom.items(), 1):
        items = [(material, shape) for material, shape in items if material not in {'shell', 'lid', 'foam'}]
        if not items:
            continue
        group = doc.addObject('App::DocumentObjectGroup', f'Reference{i}')
        electronics.addObject(group)
        group.Label = label
        for material in dict.fromkeys(material for material, _ in items):
            samples = [shape for mat, shape in items if mat == material]
            feature(doc, group, f'Reference{i}_{material}', material,
                    Part.makeCompound(samples) if len(samples) > 1 else samples[0], material)
    doc.recompute()
    if App.GuiUp:
        import FreeCADGui as Gui
        view = Gui.activeDocument().activeView()
        view.viewAxonometric()
        view.fitAll()
    filename = f'esposc-{stem}' + ('-blank' if insert_kind == 'blank' else '') + '.FCStd'
    doc.saveAs(str(out / filename))
    App.closeDocument(doc.Name)
    print(f'{filename}: {len(manufacture)} корпусных деталей; экран поднят на {rise:.1f} мм относительно исходной модели')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--insert', choices=('combo', 'blank'), default='combo')
    parser.add_argument('--out', type=Path, default=HERE)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    profiles = subprocess.check_output(['node', str(HERE / 'enclosure_geometry.mjs'), args.insert])
    for scene in json.loads(profiles):
        build(scene, args.out.resolve())


if __name__ == '__main__':
    main()
