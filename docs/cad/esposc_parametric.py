"""Build a fully parametric FreeCAD document of the printed "Каркас" variant.

Everything lives in one .FCStd:

* Spreadsheet "PARAMS" - every dimension, with aliases and formulas for the
  derived skeleton values;
* one PartDesign Body per printed part, each a chain of Sketches and Pads
  whose dimensions are expressions bound to PARAMS;
* the three sheet walls as separate bodies (cutting templates).

The document is the source of truth: open it in FreeCAD and edit sketches,
parameters or feature order. Run this script only to rebuild it from scratch.

Usage (inside FreeCAD):
    freecad.cmd docs/cad/esposc_parametric.py [--out PATH]
"""
import argparse
import math
import re
from pathlib import Path

import FreeCAD as App
import Part
import Sketcher

C = Sketcher.Constraint

# Sketch origins are shifted by the old model origin so that local sketch
# coordinates equal the frame coordinates used everywhere below (0..171 x
# 0..125). The shift is a coordinate choice, not a dimension.
SHIFT = 5.5

ROOTS = [
    # skeleton
    ('frame_x', 160.0),
    ('frame_y', 114.0),
    ('wall_t', 2.5),
    ('edge_margin', 3.0),
    ('wall_trim', 0.3),
    # corner posts and fastener
    ('post', 9.0),
    ('post_web', 1.9),
    ('post_h', 38.0),
    ('screw_x', 4.1),
    ('screw_r', 1.25),
    ('bolt_r', 1.7),
    ('panel_into_post', 1.6),
    # bottom frame
    ('base_t', 2.5),
    ('rail_h', 4.0),
    ('skin_t', 1.5),
    ('skin_overlap', 0.6),
    ('win_r', 1.2),
    ('shelf_x0', 15.0),
    ('shelf_x1', 156.0),
    ('shelf_y1', 40.5),
    ('carrier_x0', 83.5),
    ('carrier_x1', 92.5),
    ('carrier_x2', 143.5),
    ('carrier_x3', 152.5),
    ('carrier_y0', 37.5),
    ('carrier_y1', 113.0),
    # cable reliefs in the rear rails
    ('ri_a0', 38.7), ('ri_a1', 58.3),
    ('ri_b0', 96.5), ('ri_b1', 106.5),
    ('ri_c0', 112.6), ('ri_c1', 126.4),
    ('ri_y1', 7.5), ('ri_d', 1.75),
    ('ro_a0', 43.0), ('ro_a1', 54.0),
    ('ro_b0', 111.0), ('ro_b1', 128.0),
    ('ro_y1', 2.75), ('ro_d', 1.8),
    ('relief_z0', 1.7),
    ('relief_z1', 4.2),
    # sheet walls
    ('sheet_t', 3.0),
    ('sheet_clear', 0.3),
    ('guide_t', 1.6),
    ('guide_depth', 4.0),
    ('usb_pocket_x', 52.3),
    ('usb_pocket_z', 18.33),
    ('usb_pocket_w', 9.6),
    ('usb_pocket_d', 4.2),
    ('usb_pocket_t', 1.6),
    # lid
    ('lid_t', 2.5),
    ('lid_r', 1.2),
    ('rim_r', 5.0),
    ('rim_t', 1.5),
    ('rim_margin', 3.0),
    ('floor_inset', 12.0),
    # display panel opening (frame coordinates)
    ('disp_x', 8.0),
    ('disp_y', 7.35),
    ('disp_w', 87.1),
    ('disp_r', 2.0),
    # removable insert opening
    ('ins_x0', 99.5),
    ('ins_y0', 13.5),
    ('ins_w', 58.0),
    ('ins_d', 98.0),
    ('ins_r', 3.0),
    # printed insert
    ('insert_x0', 99.8),
    ('insert_y0', 13.8),
    ('insert_w', 57.4),
    ('insert_d', 97.4),
    ('insert_r', 2.7),
    ('insert_hole_x0', 107.5),
    ('insert_hole_y0', 45.5),
    ('insert_pitch', 14.0),
    ('insert_hole', 12.0),
    ('insert_hole_r', 1.5),
    # encoders in the lid
    ('enc_x0', 10.75),
    ('enc_dx', 21.5),
    ('enc_y', 103.1),
    ('enc_r', 3.7),
    # encoder board reliefs
    ('enc_notch_y0', 117.6),
    ('enc_notch_y1', 120.85),
    ('enc_notch_z0', 30.25),
    ('enc_notch_z1', 32.05),
    ('enc_notch_x0', 6.75),
    ('enc_notch_x1', 25.75),
    # display mounting legs and clips
    ('disp_left', 8.3),
    ('disp_size', 86.5),
    ('leg_x0', 6.15),
    ('leg_x1', 8.0),
    ('leg_y0', 26.65),
    ('leg_y1', 73.65),
    ('leg_half', 3.5),
    ('leg_z0', 26.9),
    ('toe_z1', 29.1),
    ('toe_l_x1', 9.75),
    ('toe_r_x0', 93.35),
    ('leg_bore_r', 0.825),
    ('leg_bore_depth', 2.4),
    ('boss_r', 2.05),
    ('clip_z0', 41.6),
    ('clip_z1', 43.5),
    ('clip_bore_r', 1.15),
    ('clip_l_x0', 8.0),
    ('clip_l_x1', 9.75),
    ('clip_r_x0', 93.35),
    ('clip_r_x1', 99.3),
    # connectors on the rear panel (frame coordinates)
    ('out_x', 48.5),
    ('out_z', 6.1),
    ('out_r', 3.1),
    ('bsp_x0', 112.6),
    ('bsp_z0', 3.3),
    ('bsp_w', 13.8),
    ('bsp_d', 6.4),
    ('pwr_x', 148.5),
    ('pwr_z', 9.5),
    ('pwr_w', 11.5),
    ('pwr_d', 11.5),
    ('com_x', 101.5),
    ('com_z', 9.33),
    ('com_w', 9.4),
    ('com_d', 3.8),
    ('com_pocket_w', 12.8),
    ('com_pocket_d', 7.2),
    ('com_pocket_t', 0.7),
    ('kcd_x', 148.5),
    ('kcd_z', 24.5),
    ('kcd_w', 12.2),
    ('kcd_d', 12.2),
    ('pwr_gap_x', 148.5),
    ('pwr_gap_w', 17.0),
]

DERIVED = [
    ('frame_w', 'frame_x+2*wall_t+2*edge_margin'),
    ('frame_d', 'frame_y+2*wall_t+2*edge_margin'),
    ('groove', 'sheet_t+2*sheet_clear'),
    ('post_lip', '(post-groove)/2'),
    ('post_block', 'post-post_web'),
    ('post_x1', 'frame_w-post'),
    ('post_y1', 'frame_d-post'),
    ('post_screw_far', 'post-screw_x'),
    ('win_x0', 'floor_inset'),
    ('win_y0', 'floor_inset'),
    ('win_w', 'frame_w-2*floor_inset'),
    ('win_d', 'frame_d-2*floor_inset'),
    ('skin_x0', 'win_x0-skin_overlap'),
    ('skin_y0', 'win_y0-skin_overlap'),
    ('skin_w', 'win_w+2*skin_overlap'),
    ('skin_d', 'win_d+2*skin_overlap'),
    ('rail_off', 'sheet_t/2+sheet_clear+guide_t/2'),
    ('rear_off', 'wall_t/2+sheet_clear+guide_t/2'),
    ('rail_left_c', 'edge_margin+sheet_t/2'),
    ('rail_right_c', 'frame_w-edge_margin-sheet_t/2'),
    ('rail_rear_c', 'edge_margin+wall_t/2'),
    ('rail_front_c', 'frame_d-edge_margin-wall_t+sheet_t/2'),
    ('rail_span', 'frame_x+2*wall_t-2*sheet_t-2*(post+1)'),
    ('rail_span_y', 'frame_y-2*(post+1)'),
    ('lid_z', 'post_h'),
    ('lid_top', 'lid_z+lid_t'),
    ('base_z', '-base_t'),
    ('sheet_inner_y0', 'post-guide_t'),
    ('sheet_inner_y1', 'frame_d-post+guide_t'),
    ('sheet_front_x0', 'post+wall_trim'),
    ('sheet_front_x1', 'frame_w-post-wall_trim'),
    ('enc_relief_y0', 'frame_d-wall_t-sheet_t'),
    ('enc_relief_d', 'enc_notch_y1-(frame_d-wall_t-sheet_t)'),
    ('rear_x0', 'post-guide_t'),
    ('rear_x1', 'frame_w-post+guide_t'),
    ('rear_y0', 'edge_margin'),
    ('rear_y1', 'edge_margin+wall_t'),
    ('disp_left_r', 'disp_left+disp_size'),
    ('ins_x1', 'ins_x0+ins_w'),
    ('ins_y1', 'ins_y0+ins_d'),
    ('insert_x1', 'insert_x0+insert_w'),
    ('insert_y1', 'insert_y0+insert_d'),
    ('rim_x0', 'ins_x0-rim_margin'),
    ('rim_y0', 'ins_y0-rim_margin'),
    ('rim_w', 'ins_w+2*rim_margin'),
    ('rim_d', 'ins_d+2*rim_margin'),
    ('leg_r_x0', 'disp_left_r+0.3'),
    ('leg_r_x1', 'disp_left_r+4.3'),
    ('axis_l', 'disp_left-2.4'),
    ('axis_r', 'disp_left_r+2.4'),
    ('leg_pad_h', 'lid_top-leg_z0'),
    ('leg_bore_z', 'lid_top-leg_bore_depth'),
    ('boss_h', 'clip_z0-lid_z'),
    ('beam_h', 'clip_z1-clip_z0'),
    ('clip_bore_h', 'clip_z1-lid_z+0.3'),
    ('ri_h', 'ri_y1-ri_d'),
    ('ro_h', 'ro_y1-ro_d'),
]

PARAMS = {name: val for name, val in ROOTS}
for name, formula in DERIVED:
    PARAMS[name] = float(eval(formula, {'__builtins__': {}}, PARAMS))

ID = re.compile(r'(?<![\w.])([A-Za-z_][A-Za-z0-9_]*)(?![\w(])')


def fc_expr(text):
    def repl(m):
        name = m.group(1)
        return 'PARAMS.' + name if name in PARAMS else name
    return ID.sub(repl, text)


def value(text):
    if isinstance(text, (int, float)):
        return float(text)
    return float(eval(text, {'__builtins__': {}}, PARAMS))


def expr_of(text):
    return None if isinstance(text, (int, float)) else fc_expr(text)


class Sketch:
    """Sketch of one part: primitives with real constraints, dimensions bound
    to PARAMS."""

    def __init__(self, body, name, plane, n=0.0, label=None):
        self.sk = body.newObject('Sketcher::SketchObject', name)
        if label:
            self.sk.Label = label
        support = {'XY': 'XY_Plane', 'XZ': 'XZ_Plane', 'YZ': 'YZ_Plane'}[plane]
        self.sk.AttachmentSupport = [(self.sk.Document.getObject(support), '')]
        self.sk.MapMode = 'FlatFace'
        depth = value(n)
        base = {'XY': App.Vector(-SHIFT, -SHIFT, depth),
                'XZ': App.Vector(-SHIFT, 0.0, -depth),
                'YZ': App.Vector(-SHIFT, 0.0, depth)}[plane]
        self.sk.AttachmentOffset = App.Placement(base, App.Rotation())
        self._pending = []

    def _bind(self, index, expr):
        expr = expr_of(expr)
        if expr:
            self._pending.append((index, expr))

    def _dx(self, geo, pos, dim):
        i = self.sk.addConstraint(C('DistanceX', geo, pos, value(dim)))
        self._bind(i, dim)

    def _dy(self, geo, pos, dim):
        i = self.sk.addConstraint(C('DistanceY', geo, pos, value(dim)))
        self._bind(i, dim)

    def rect(self, x, y, x1, y1):
        g = self.sk.GeometryCount
        pts = [(value(x), value(y)), (value(x1), value(y)),
               (value(x1), value(y1)), (value(x), value(y1))]
        for i in range(4):
            self.sk.addGeometry(Part.LineSegment(App.Vector(*pts[i], 0),
                                                 App.Vector(*pts[(i + 1) % 4], 0)), False)
        for i in range(4):
            self.sk.addConstraint(C('Coincident', g + i, 2, g + (i + 1) % 4, 1))
        self.sk.addConstraint(C('Horizontal', g))
        self.sk.addConstraint(C('Vertical', g + 1))
        self.sk.addConstraint(C('Horizontal', g + 2))
        self.sk.addConstraint(C('Vertical', g + 3))
        self._dx(g, 1, x)
        self._dy(g, 1, y)
        self._dx(g, 2, x1)
        self._dy(g + 1, 2, y1)
        return g

    def rrect(self, x, y, x1, y1, r):
        g = self.sk.GeometryCount
        X0, Y0, X1, Y1, R = value(x), value(y), value(x1), value(y1), value(r)
        for a, b in (((X0 + R, Y0), (X1 - R, Y0)), ((X1, Y0 + R), (X1, Y1 - R)),
                     ((X1 - R, Y1), (X0 + R, Y1)), ((X0, Y1 - R), (X0, Y0 + R))):
            self.sk.addGeometry(Part.LineSegment(App.Vector(*a, 0), App.Vector(*b, 0)), False)
        h = math.pi / 2
        for (cx, cy), u1, u2 in (((X1 - R, Y0 + R), -h, 0.0), ((X1 - R, Y1 - R), 0.0, h),
                                 ((X0 + R, Y1 - R), h, 2 * h), ((X0 + R, Y0 + R), 2 * h, 3 * h)):
            self.sk.addGeometry(Part.ArcOfCircle(
                Part.Circle(App.Vector(cx, cy, 0), App.Vector(0, 0, 1), R), u1, u2), False)
        for i in range(4):
            self.sk.addConstraint(C('Coincident', g + i, 2, g + 4 + i, 1))
            self.sk.addConstraint(C('Coincident', g + 4 + i, 2, g + (i + 1) % 4, 1))
        self.sk.addConstraint(C('Horizontal', g))
        self.sk.addConstraint(C('Horizontal', g + 2))
        self.sk.addConstraint(C('Vertical', g + 1))
        self.sk.addConstraint(C('Vertical', g + 3))
        i = self.sk.addConstraint(C('Radius', g + 4, R))
        self._bind(i, r)
        for k in range(1, 4):
            self.sk.addConstraint(C('Equal', g + 4, g + 4 + k))
        self._dx(g, 1, f'({x})+({r})' if isinstance(x, str) else X0 + R)
        self._dy(g, 1, y)
        self._dx(g, 2, f'({x1})-({r})' if isinstance(x1, str) else X1 - R)
        self._dy(g + 1, 2, f'({y1})-({r})' if isinstance(y1, str) else Y1 - R)
        return g

    def circle(self, cx, cy, r):
        g = self.sk.GeometryCount
        self.sk.addGeometry(Part.Circle(App.Vector(value(cx), value(cy), 0),
                                        App.Vector(0, 0, 1), value(r)), False)
        i = self.sk.addConstraint(C('Radius', g, value(r)))
        self._bind(i, r)
        self._dx(g, 3, cx)
        self._dy(g, 3, cy)
        return g

    def poly(self, pts):
        n = len(pts)
        g = self.sk.GeometryCount
        for i in range(n):
            a = (value(pts[i][0]), value(pts[i][1]))
            b = (value(pts[(i + 1) % n][0]), value(pts[(i + 1) % n][1]))
            self.sk.addGeometry(Part.LineSegment(App.Vector(*a, 0), App.Vector(*b, 0)), False)
        for i in range(n):
            self.sk.addConstraint(C('Coincident', g + i, 2, g + (i + 1) % n, 1))
        for i in range(n):
            self._dx(g + i, 1, pts[i][0])
            self._dy(g + i, 1, pts[i][1])
        return g

    def finish(self):
        for index, expr in self._pending:
            self.sk.setExpression(f'Constraints[{index}]', expr)
        self._pending = []
        free = self.sk.solve()
        if free:
            raise RuntimeError(f'{self.sk.Name}: not fully constrained ({free} DOF)')
        return self.sk


def pad(body, sketch, length, name, reverse=False):
    p = body.newObject('PartDesign::Pad', name)
    p.Profile = sketch
    p.Length = value(length)
    if isinstance(length, str):
        p.setExpression('Length', fc_expr(length))
    p.Reversed = reverse
    return p


def pocket(body, sketch, length, name, reverse=False):
    p = body.newObject('PartDesign::Pocket', name)
    p.Profile = sketch
    p.Length = value(length)
    if isinstance(length, str):
        p.setExpression('Length', fc_expr(length))
    p.Reversed = reverse
    return p


# ---------------------------------------------------------------------------
def build_base_frame(doc, group):
    body = doc.addObject('PartDesign::Body', 'BaseFrame')
    body.Label = 'Нижний каркас'
    group.addObject(body)

    s = Sketch(body, 'BasePlate', 'XY', n='-base_t', label='Плита')
    s.rect('0', '0', 'frame_w', 'frame_d')
    s.rrect('win_x0', 'win_y0', 'win_x0+win_w', 'win_y0+win_d', 'win_r')
    for px, py in (('screw_x', 'screw_x'), ('frame_w-screw_x', 'screw_x'),
                   ('screw_x', 'frame_d-screw_x'), ('frame_w-screw_x', 'frame_d-screw_x')):
        s.circle(px, py, 'bolt_r')
    pad(body, s.finish(), 'base_t', 'Plate')

    s = Sketch(body, 'BaseSkin', 'XY', n='-base_t', label='Дно 1,5 мм')
    s.rrect('skin_x0', 'skin_y0', 'skin_x0+skin_w', 'skin_y0+skin_d', 'win_r')
    pad(body, s.finish(), 'skin_t', 'Skin')

    s = Sketch(body, 'BaseShelf', 'XY', n='-base_t', label='Полка и рёбра')
    s.rect('shelf_x0', 'edge_margin', 'shelf_x1', 'shelf_y1')
    s.rect('carrier_x0', 'carrier_y0', 'carrier_x1', 'carrier_y1')
    s.rect('carrier_x2', 'carrier_y0', 'carrier_x3', 'carrier_y1')
    pad(body, s.finish(), 'base_t', 'Shelf')

    s = Sketch(body, 'BaseRails', 'XY', n='0', label='Направляющие стенок')
    for cx in ('rail_left_c+rail_off', 'rail_left_c-rail_off',
               'rail_right_c+rail_off', 'rail_right_c-rail_off'):
        s.rect(f'{cx}-guide_t/2', 'frame_d/2-rail_span_y/2',
               f'{cx}+guide_t/2', 'frame_d/2+rail_span_y/2')
    for cy in ('rail_rear_c+rear_off', 'rail_rear_c-rear_off'):
        s.rect('frame_w/2-rail_span/2', f'{cy}-guide_t/2',
               'pwr_gap_x-pwr_gap_w/2', f'{cy}+guide_t/2')
    for cy in ('rail_front_c+rail_off', 'rail_front_c-rail_off'):
        s.rect('frame_w/2-rail_span/2', f'{cy}-guide_t/2',
               'frame_w/2+rail_span/2', f'{cy}+guide_t/2')
    pad(body, s.finish(), 'rail_h', 'Rails')

    # Cable overmoulds need windows in the rear rails.
    s = Sketch(body, 'InnerReliefs', 'XZ', n='ri_y1', label='Вырезы внутренней направляющей')
    for a, b in (('ri_a0', 'ri_a1'), ('ri_b0', 'ri_b1'), ('ri_c0', 'ri_c1')):
        s.rect(a, 'relief_z0', b, 'relief_z1')
    pocket(body, s.finish(), 'ri_d', 'InnerReliefCut')

    s = Sketch(body, 'OuterReliefs', 'XZ', n='ro_y1', label='Вырезы наружной направляющей')
    for a, b in (('ro_a0', 'ro_a1'), ('ro_b0', 'ro_b1')):
        s.rect(a, 'relief_z0', b, 'relief_z1')
    pocket(body, s.finish(), 'ro_d', 'OuterReliefCut')
    return body


def build_posts(doc, group):
    corners = ((False, False), (True, False), (False, True), (True, True))
    for index, (mx, my) in enumerate(corners, 1):
        body = doc.addObject('PartDesign::Body', f'CornerPost{index}')
        body.Label = f'Стойка {index}'
        group.addObject(body)

        def ax(u, mx=mx):
            return f'({u})' if not mx else f'post-({u})'

        def ay(u, my=my):
            return f'({u})' if not my else f'post-({u})'

        s = Sketch(body, 'Profile', 'XY', n='0', label='Профиль стойки')
        s.poly([(ax('0'), ay('0')), (ax('post'), ay('0')),
                (ax('post'), ay('post_lip')), (ax('post_block'), ay('post_lip')),
                (ax('post_block'), ay('post_block')), (ax('post_lip'), ay('post_block')),
                (ax('post_lip'), ay('post')), (ax('0'), ay('post'))])
        s.circle(ax('screw_x'), ay('screw_x'), 'screw_r')
        pad(body, s.finish(), 'post_h', 'Post')

        if index == 3:
            s = Sketch(body, 'EncoderNotch', 'XZ', n='enc_notch_y1',
                       label='Вырез под плату энкодера')
            s.rect('enc_notch_x0', 'enc_notch_z0', 'enc_notch_x1', 'enc_notch_z1')
            pocket(body, s.finish(), 'enc_notch_y1-enc_notch_y0', 'EncoderNotchCut')


def build_rear_panel(doc, group):
    body = doc.addObject('PartDesign::Body', 'RearPanel')
    body.Label = 'Задняя панель'
    group.addObject(body)
    s = Sketch(body, 'Panel', 'XZ', n='rear_y1', label='Панель')
    s.rect('rear_x0', '0', 'rear_x1', 'post_h')
    s.circle('out_x', 'out_z', 'out_r')
    s.rect('bsp_x0', 'bsp_z0', 'bsp_x0+bsp_w', 'bsp_z0+bsp_d')
    s.circle('pwr_x', 'pwr_z', 'pwr_w/2')
    s.circle('kcd_x', 'kcd_z', 'kcd_w/2')
    s.rrect('com_x-com_w/2', 'com_z-com_d/2', 'com_x+com_w/2', 'com_z+com_d/2', 'com_d/2')
    pad(body, s.finish(), 'wall_t', 'PanelPlate')

    s = Sketch(body, 'ComPocket', 'XZ', n='rear_y1', label='Карман USB-C')
    s.rrect('com_x-com_pocket_w/2', 'com_z-com_pocket_d/2',
            'com_x+com_pocket_w/2', 'com_z+com_pocket_d/2', 'com_pocket_d/2')
    pocket(body, s.finish(), 'com_pocket_t', 'ComPocketCut')
    return body


def build_lid(doc, group):
    body = doc.addObject('PartDesign::Body', 'Lid')
    body.Label = 'Крышка'
    group.addObject(body)

    s = Sketch(body, 'LidPlate', 'XY', n='lid_z', label='Плита крышки')
    s.rrect('0', '0', 'frame_w', 'frame_d', 'lid_r')
    s.rrect('disp_x', 'disp_y', 'disp_x+disp_w', 'disp_y+disp_w', 'disp_r')
    for px, py in (('screw_x', 'screw_x'), ('frame_w-screw_x', 'screw_x'),
                   ('screw_x', 'frame_d-screw_x'), ('frame_w-screw_x', 'frame_d-screw_x')):
        s.circle(px, py, 'bolt_r')
    for k in range(4):
        s.circle(f'enc_x0+{k}*enc_dx', 'enc_y', 'enc_r')
    s.rrect('ins_x0', 'ins_y0', 'ins_x0+ins_w', 'ins_y0+ins_d', 'ins_r')
    pad(body, s.finish(), 'lid_t', 'Plate')

    s = Sketch(body, 'LidRim', 'XY', n='lid_z-rim_t', label='Рамка окна вставки')
    s.rrect('rim_x0', 'rim_y0', 'rim_x0+rim_w', 'rim_y0+rim_d', 'rim_r')
    s.rrect('ins_x0', 'ins_y0', 'ins_x0+ins_w', 'ins_y0+ins_d', 'ins_r')
    pad(body, s.finish(), 'rim_t', 'Rim')

    s = Sketch(body, 'LidRails', 'XY', n='lid_z-guide_depth', label='Направляющие стенок')
    for cx in ('rail_left_c+rail_off', 'rail_left_c-rail_off',
               'rail_right_c+rail_off', 'rail_right_c-rail_off'):
        s.rect(f'{cx}-guide_t/2', 'frame_d/2-rail_span_y/2',
               f'{cx}+guide_t/2', 'frame_d/2+rail_span_y/2')
    for cy in ('rail_rear_c+rear_off', 'rail_rear_c-rear_off'):
        s.rect('frame_w/2-rail_span/2', f'{cy}-guide_t/2',
               'pwr_gap_x-pwr_gap_w/2', f'{cy}+guide_t/2')
    for cy in ('rail_front_c+rail_off', 'rail_front_c-rail_off'):
        s.rect('frame_w/2-rail_span/2', f'{cy}-guide_t/2',
               'frame_w/2+rail_span/2', f'{cy}+guide_t/2')
    pad(body, s.finish(), 'guide_depth', 'Rails')

    s = Sketch(body, 'Legs', 'XY', n='leg_z0', label='Ножки экрана')
    for y in ('leg_y0', 'leg_y1'):
        s.rect('leg_x0', f'{y}-leg_half', 'leg_x1', f'{y}+leg_half')
        s.rect('leg_r_x0', f'{y}-leg_half', 'leg_r_x1', f'{y}+leg_half')
    pad(body, s.finish(), 'leg_pad_h', 'Legs')

    s = Sketch(body, 'Toes', 'XY', n='leg_z0', label='Пятки ножек')
    for y in ('leg_y0', 'leg_y1'):
        s.rect('leg_x0', f'{y}-leg_half', 'toe_l_x1', f'{y}+leg_half')
        s.rect('toe_r_x0', f'{y}-leg_half', 'leg_r_x1', f'{y}+leg_half')
    pad(body, s.finish(), 'toe_z1-leg_z0', 'Toes')

    s = Sketch(body, 'LegBores', 'XY', n='lid_top', label='Пилоты M2 прижимов')
    for y in ('leg_y0', 'leg_y1'):
        for x in ('axis_l', 'axis_r'):
            s.circle(x, y, 'leg_bore_r')
    pocket(body, s.finish(), 'leg_bore_depth+0.1', 'Bores')
    return body


def build_clips(doc, group):
    for index, (left, y) in enumerate(((True, 'leg_y0'), (True, 'leg_y1'),
                                       (False, 'leg_y0'), (False, 'leg_y1')), 1):
        body = doc.addObject('PartDesign::Body', f'DisplayClip{index}')
        body.Label = f'Прижим экрана {index}'
        group.addObject(body)
        x0, x1 = ('clip_l_x0', 'clip_l_x1') if left else ('clip_r_x0', 'clip_r_x1')
        axis = 'axis_l' if left else 'axis_r'
        s = Sketch(body, 'Boss', 'XY', n='lid_z', label='Бобышка')
        s.circle(axis, y, 'boss_r')
        pad(body, s.finish(), 'boss_h', 'BossPad')
        s = Sketch(body, 'Beam', 'XY', n='clip_z0', label='Планка')
        s.rect(x0, f'{y}-leg_half', x1, f'{y}+leg_half')
        pad(body, s.finish(), 'beam_h', 'BeamPad')
        s = Sketch(body, 'Bore', 'XY', n='clip_z1+0.1', label='Винт M2')
        s.circle(axis, y, 'clip_bore_r')
        pocket(body, s.finish(), 'clip_bore_h', 'BoreCut')


def build_insert(doc, group):
    body = doc.addObject('PartDesign::Body', 'Insert')
    body.Label = 'Вставка 4x4'
    group.addObject(body)
    s = Sketch(body, 'InsertPlate', 'XY', n='lid_z', label='Плита вставки')
    s.rrect('insert_x0', 'insert_y0', 'insert_x0+insert_w', 'insert_y0+insert_d', 'insert_r')
    for r in range(4):
        for c in range(4):
            cx = f'insert_hole_x0+{c}*insert_pitch'
            cy = f'insert_hole_y0+{r}*insert_pitch'
            s.rrect(f'{cx}-insert_hole/2', f'{cy}-insert_hole/2',
                    f'{cx}+insert_hole/2', f'{cy}+insert_hole/2', 'insert_hole_r')
    pad(body, s.finish(), 'lid_t', 'InsertPad')
    return body


def build_sheets(doc, group):
    for name, label, x in (('SheetLeft', 'Стенка из листа - левая', 'edge_margin'),
                           ('SheetRight', 'Стенка из листа - правая',
                            'frame_w-edge_margin-sheet_t')):
        body = doc.addObject('PartDesign::Body', name)
        body.Label = label
        group.addObject(body)
        s = Sketch(body, 'Outline', 'YZ', n=x, label='Контур')
        s.rect('sheet_inner_y0', '0', 'sheet_inner_y1', 'post_h')
        pad(body, s.finish(), 'sheet_t', 'Sheet')
        if name == 'SheetRight':
            s = Sketch(body, 'UsbPocket', 'YZ', n='frame_w-edge_margin-sheet_t',
                       label='Карман USB')
            s.rrect('usb_pocket_x-usb_pocket_w/2', 'usb_pocket_z-usb_pocket_d/2',
                    'usb_pocket_x+usb_pocket_w/2', 'usb_pocket_z+usb_pocket_d/2',
                    'usb_pocket_d/2')
            pocket(body, s.finish(), 'usb_pocket_t', 'UsbPocketCut')

    body = doc.addObject('PartDesign::Body', 'SheetFront')
    body.Label = 'Стенка из листа - передняя'
    group.addObject(body)
    s = Sketch(body, 'Outline', 'XZ', n='frame_d-wall_t', label='Контур')
    s.rect('sheet_front_x0', '0', 'sheet_front_x1', 'post_h')
    pad(body, s.finish(), 'sheet_t', 'Sheet')
    s = Sketch(body, 'EncoderRelief', 'XZ', n='enc_relief_y0', label='Вырез под энкодер')
    s.rect('enc_notch_x0', 'enc_notch_z0', 'enc_notch_x1', 'enc_notch_z1')
    pocket(body, s.finish(), 'enc_relief_d', 'EncoderReliefCut', reverse=True)


def build_document():
    doc = App.newDocument('EsposcFrameParametric')
    doc.Label = 'esposc - Каркас (параметрическая модель)'

    sheet = doc.addObject('Spreadsheet::Sheet', 'PARAMS')
    sheet.Label = 'Параметры'
    sheet.set('A1', 'Имя')
    sheet.set('B1', 'Значение')
    sheet.set('C1', 'Формула')
    row = 2
    for name, val in ROOTS:
        sheet.set(f'A{row}', name)
        sheet.set(f'B{row}', str(val))
        sheet.setAlias(f'B{row}', name)
        row += 1
    for name, formula in DERIVED:
        sheet.set(f'A{row}', name)
        sheet.set(f'B{row}', '=' + formula)
        sheet.set(f'C{row}', formula)
        sheet.setAlias(f'B{row}', name)
        row += 1
    doc.recompute()

    group = doc.addObject('App::DocumentObjectGroup', 'Enclosure')
    group.Label = 'Детали корпуса'
    build_base_frame(doc, group)
    build_posts(doc, group)
    build_rear_panel(doc, group)
    build_lid(doc, group)
    build_clips(doc, group)
    build_insert(doc, group)
    build_sheets(doc, group)
    doc.recompute()
    return doc


def report(doc):
    for obj in doc.Objects:
        if obj.TypeId != 'PartDesign::Body':
            continue
        shape = obj.Shape
        if not shape.Faces:
            print(f'  {obj.Name:14s} EMPTY')
            continue
        bb = shape.BoundBox
        print(f'  {obj.Name:14s} vol={shape.Volume:9.1f} faces={len(shape.Faces)} '
              f'bbox=({bb.XMin:.2f}..{bb.XMax:.2f}, {bb.YMin:.2f}..{bb.YMax:.2f}, '
              f'{bb.ZMin:.2f}..{bb.ZMax:.2f})')


def main():
    parser = argparse.ArgumentParser(description='Build the parametric enclosure.')
    parser.add_argument('--out', type=Path,
                        default=Path(__file__).resolve().parent / 'esposc-parametric.FCStd')
    args, _ = parser.parse_known_args()
    doc = build_document()
    doc.saveAs(str(args.out))
    print(f'saved {args.out}')
    report(doc)


main()
