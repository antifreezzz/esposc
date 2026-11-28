"""Export housing-only FreeCAD documents and print-oriented STL archives."""
import argparse
from pathlib import Path
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile

import FreeCAD as App
import Mesh
import MeshPart
import Part

from build_enclosures import box, clearance, solid

HERE = Path(__file__).resolve().parent
V = App.Vector
X = V(1, 0, 0)
Y = V(0, 1, 0)
Z = V(0, 0, 1)

# Rotations apply to the assembled CAD coordinates. The outer faces of the lid,
# insert, panels and clips sit on the bed. The base and posts stand upright.
PRINT_POSES = {
    'Bathtub': ('body', Z, 0),
    'BaseFrame': ('base-frame', Z, 0),
    'Cover': ('lid', X, 180),
    'Insert': ('insert', X, 180),
    'RearPanel': ('rear-panel', X, -90),
    'Sheet1': ('left-wall', Y, -90),
    'Sheet2': ('right-wall', Y, 90),
    'Sheet3': ('front-wall', X, 90),
}
for i, corner in enumerate(('rear-left', 'rear-right', 'front-left', 'front-right'), 1):
    PRINT_POSES[f'CornerPost{i}'] = (f'corner-post-{corner}', Z, 0)
for i, side in enumerate(('left-rear', 'left-front', 'right-rear', 'right-front'), 1):
    PRINT_POSES[f'DisplayClip{i}'] = (f'display-clip-{side}', X, 180)


def jack_window(x, z, y_start, y_end, width, height, style):
    """A solid gauge along the plug axis, 0.02 mm smaller per edge."""
    w, h = width / 2 - 0.02, height / 2 - 0.02

    def round_end(at_x):
        return Part.makeCylinder(h, y_end - y_start, V(at_x, y_start, z), Y)

    if style == 'round':
        return round_end(x)
    if style == 'slot':
        shoulder = w - h
        return box(x - shoulder, x + shoulder, y_start, y_end, z - h, z + h).fuse(
            [round_end(x - shoulder), round_end(x + shoulder)])
    return box(x - w, x + w, y_start, y_end, z - h, z + h)


def check_connectors(doc, frame):
    # Rear panel outer face at y=2.5. Plate COM sits on the right at x=162.5.
    checks = [
        ('BSP USB-A', 114 if frame else 124, 6.5, 13.8, 6.4, 'rectangle'),
        ('OUT', 43 if frame else 92.5, 6.1, 6.2, 6.2, 'round'),
    ]
    if frame:
        checks += [('5 V USB-C M11', 143, 9.5, 11.5, 11.5, 'round'),
                   ('KCD11', 143, 24.5, 12.2, 12.2, 'round'),
                   ('COM USB-C', 96, 9.33, 9.4, 3.8, 'slot')]
    else:
        checks += [('5 V USB-C', 143, 5.23, 9.4, 3.8, 'slot')]

    probes = [(name, jack_window(x, z, -4, 3.5, w, h, kind))
              for name, x, z, w, h, kind in checks]
    x, z = (96, 9.33) if frame else (143, 5.23)
    probes.append(('Наружный карман USB-C', jack_window(x, z, 0.72, 3.5, 12.8, 7.2, 'slot')))
    if frame:
        # Keep bulkier cable overmolds clear of the rails outside the panel.
        for name, x, z, width, height, style in [
            ('Штекер OUT', 43, 6.1, 10.0, 10.0, 'round'),
            ('Штекер BSP', 114, 6.5, 16.5, 10.0, 'rectangle'),
            ('Фланец 5 V', 143, 9.5, 14.4, 14.4, 'round'),
            ('Фланец KCD11', 143, 24.5, 14.4, 14.4, 'round'),
        ]:
            probes.append((name, jack_window(x, z, 2.52, 5.0, width, height, style)))
    else:
        for name, start, width, height in [('COM USB-C справа', 159, 9.4, 3.8),
                                           ('Наружный карман COM справа', 160.72, 12.8, 7.2)]:
            probe = jack_window(58.6, 9.33, start, 163.5, width, height, 'slot')
            probe.rotate(V(), Z, -90)
            probes.append((name, probe))

    parts = [obj for obj in doc.Enclosure.Group if obj.Name in ('Bathtub', 'BaseFrame', 'Cover', 'RearPanel')]
    for name, probe in probes:
        for part in parts:
            if probe.BoundBox.intersect(part.Shape.BoundBox):
                clearance(f'{name} / {part.Label}', probe, part.Shape)
    print(f'{doc.Label}: {len(probes)} проверок прохода USB, аудио и питания')


def write_mesh(obj, path):
    _, axis, angle = PRINT_POSES[obj.Name]
    shape = solid(obj.Label, obj.Shape.copy())
    if angle:
        shape.rotate(V(), axis, angle)
    bounds = shape.BoundBox
    shape.translate(V(-bounds.XMin, -bounds.YMin, -bounds.ZMin))
    mesh = MeshPart.meshFromShape(Shape=shape, LinearDeflection=0.035, AngularDeflection=0.12, Relative=False)
    if not mesh.isSolid() or mesh.hasNonManifolds():
        raise ValueError(f'{path.name}: mesh is not watertight')
    mesh.write(str(path))
    check = Mesh.Mesh(str(path))
    if not check.isSolid() or check.hasNonManifolds() or abs(check.BoundBox.ZMin) > 1e-5:
        raise ValueError(f'{path.name}: invalid STL on readback')


def export(source, out, stem):
    frame = stem == 'esposc-frame'
    original = App.openDocument(str(source / f'{stem}.FCStd'))
    try:
        check_connectors(original, frame)
        label = 'Каркас' if frame else 'Плита 1'
        doc = App.newDocument('PrintFrame' if frame else 'PrintPlate')
        try:
            doc.Label = f'esposc — {label} — детали для печати'
            group = doc.addObject('App::DocumentObjectGroup', 'Enclosure')
            group.Label = 'Детали корпуса'
            for obj in original.Enclosure.Group:
                piece = doc.addObject('Part::Feature', obj.Name)
                piece.Label = obj.Label
                piece.Shape = obj.Shape.copy()
                group.addObject(piece)
                if App.GuiUp:
                    piece.ViewObject.ShapeColor = obj.ViewObject.ShapeColor
                    piece.ViewObject.LineColor = obj.ViewObject.LineColor
            doc.recompute()
            if App.GuiUp:
                import FreeCADGui as Gui
                view = Gui.activeDocument().activeView()
                view.viewAxonometric()
                view.fitAll()

            with TemporaryDirectory(dir=out) as temp:
                staging = Path(temp)
                model = staging / f'{stem}-print.FCStd'
                archive = staging / f'{stem}-stl.zip'
                doc.saveAs(str(model))
                with ZipFile(archive, 'w', compression=ZIP_DEFLATED) as package:
                    for piece in group.Group:
                        name, _, _ = PRINT_POSES[piece.Name]
                        mesh_file = staging / f'{name}.stl'
                        write_mesh(piece, mesh_file)
                        package.write(mesh_file, arcname=mesh_file.name)
                for file in (model, archive):
                    file.replace(out / file.name)
            print(f'{stem}: {len(group.Group)} деталей в FCStd и STL')
        finally:
            App.closeDocument(doc.Name)
    finally:
        App.closeDocument(original.Name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, default=HERE)
    parser.add_argument('--out', type=Path, default=HERE / 'print')
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    for stem in ('esposc-plate-1', 'esposc-frame'):
        export(args.source.resolve(), args.out.resolve(), stem)


if __name__ == '__main__':
    main()
