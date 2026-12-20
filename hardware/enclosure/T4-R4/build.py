"""Round T4 white revision 4. Dimensions in mm. +X is USB, print face up.
Run python build.py with numpy, trimesh and manifold3d. All STL exports use print coordinates.
"""

import sys

import manifold3d as md
import numpy as np
import trimesh

M = md.Manifold
# z=0 is the battery floor. The body and cover are shifted to the bed on export.
R, inner, rim, H = 26, 24, 21.65, 28.68
table = -1.8
cover_bottom = -1.6
post_drop = 8.08
post_seat = H - post_drop
seat_web = 4.0
usb_top = 15.9
usb_w, usb_h = 13.6, 7.2
usb_z = usb_top - usb_h / 2
seat = 3.4
posts = [(-11.811, -15.621), (11.811, -15.621), (0, 19.431)]
feet = [(i * 17.5, j * 10) for i in [-1, 1] for j in [-1, 1]]


def cyl(x, y, z, r, h, n=72, r2=-1):
    return M.cylinder(h, r, r2, n).translate((x, y, z))


def disc(z, r, h, r2=-1):
    return cyl(0, 0, z, r, h, 192, r2)


def b(x, y, z, w, d, h):
    return M.cube((w, d, h)).translate((x - w / 2, y - d / 2, z))


def union(seq):
    return M.batch_boolean(list(seq), md.OpType.Add)


def rnd(x, y, z, w, d, h, r):
    return M.batch_hull(
        [
            cyl(x + i * (w / 2 - r), y + j * (d / 2 - r), z, r, h, 32)
            for i in [-1, 1]
            for j in [-1, 1]
        ]
    )


def port(x0, x1, zc, w, h, r):
    return rnd(0, 0, 0, h, w, x1 - x0, r).rotate((0, 90, 0)).translate((x0, 0, zc))


def sleeve():
    z = usb_z
    return port(19.25, 27, z, usb_w, usb_h, 1.9)


def socket_cut(x, y, d):
    # Continuous pilot drilled directly into the flat seat. No lid registration socket.
    # Transition behind the 3.1 mm brass insert to a relief for PLA and the screw tip.
    z = seat + 3.1
    return union(
        [
            cyl(x, y, seat - 0.2, d / 2, 3.32),
            cyl(x, y, z, d / 2, 0.60, 72, 2.05),
            cyl(x, y, z + 0.60, 2.05, 1.12),
            cyl(x, y, z + 1.72, 2.05, 0.78, 72, 1.52),
        ]
    )


def rail(t, z, h, outer, inside):
    # One broad pad per side leaves a continuous central channel for the pack.
    # Assembly load transfers across flat faces, with no nesting of these pads.
    return disc(z, outer, h) ^ rnd(t * (inside + 8), 0, z - 0.1, 16, 29.2, h + 0.2, 1.6)


def body(pilot=3.15):
    shell = (
        disc(table, R - 0.26, 0.26, R)
        + disc(table + 0.26, R, H - table - 0.61)
        + disc(H - 0.35, R, 0.35, R - 0.35)
    )
    # inward bevel makes the top lip printable without a supported top surface
    cavity = (
        disc(table - 0.5, inner, H - 3.4 - table + 0.5)
        + disc(table - 0.01, inner + 0.32, 0.33, inner)
        + disc(H - 3.4, inner, 2.8, rim)
        + disc(H - 0.6, rim, 1.0)
    )
    # Short internal relief behind the continuous 0.6 mm rim at the switch.
    cavity += b(-21.4, 0, H - 3.5, 3.15, 9, 2.9).rotate((0, 0, 206.23 - 180))
    wall = shell - cavity
    deck = disc(8.8, 24.25, 1.2)
    parts = [wall, deck]
    cut = []
    for x, y in posts:
        # Vertical display screw access. Recessed heads cannot extend into battery compartment.
        parts += [
            cyl(x, y, 9.6, 3.72, post_seat - 9.6),
            cyl(x, y, 9.96, 4.35, 1.3, 72, 3.72),
        ]
        cut += [
            cyl(x, y, 8.3, 2.5, post_seat - seat_web - 8.3),
            cyl(x, y, 8.7, 1.235, 14),
        ]
        top = post_seat - seat_web
        cut.extend(
            [
                b(x, y, top - 0.08, 2.47, 5, 0.28) ^ cyl(x, y, top - 0.1, 2.50, 0.4),
                b(x, y, top + 0.16, 2.47, 2.47, 0.24),
            ]
        )
    for t in [-1, 1]:
        parts.append(rail(t, seat, 9.6 - seat, 24.35, 13.15))
    for x, y in feet:
        cut.append(socket_cut(x, y, pilot))
    # Slot for a detached or connected pack and a connected wire relief.
    cut.extend(
        [
            rnd(0, 0, 8.25, 9.5, 26.7, 2.25, 1.25),
            M.batch_hull(
                [cyl(-3, 11.75, 8.25, 1.65, 2.25), cyl(-10.8, 14.75, 8.25, 1.65, 2.25)]
            ),
            cyl(-10.8, 14.75, 8.25, 2.05, 2.25),
        ]
    )
    # USB tunnel. Open along the top on the inside for vertical board installation.
    parts.extend([b(22.6, 0, 6.4, 5.45, 15.8, 3.6), b(24.2, 0, 9.7, 2.6, 16.3, 7.6)])
    for t in [-1, 1]:
        parts.append(b(22.85, t * 7.6, 9.75, 3.70, 1.6, 6.8))
    # Trim reinforcements to OD before cutting the port.
    parts.append(b(17.75, 0, 7.25, 6.2, 11.3, 2.65))
    cut.extend(
        [
            sleeve(),
            port(15.4, 19.5, 12.1, 10.4, 5.8, 1.0),
            b(20.56, 0, 10, 5.90, 12.7, 7.7),
            b(20, 0, 12, 3.5, 19.5, 6.2),
        ]
    )
    # Narrow route through the shelf for the flexible antenna against the wall.
    ring = disc(8.35, 24.09, 3.4) - disc(8.0, 23.03, 4.2)
    cut.append(ring ^ b(0, 22.0, 8, 37, 17, 4))
    return (union(parts) ^ disc(table - 0.5, 26, 32)) - union(cut)


def lid():
    # Broad relieved lands share the load. The edge does not register on any boss.
    parts = [
        disc(0, 23.46, 0.24, 23.70)
        + disc(0.24, 23.7, 1.12)
        + disc(1.36, 23.7, 0.24, 23.46)
    ]
    for t in [-1, 1]:
        parts.append(rail(t, 1.40, seat - cover_bottom - 1.40, 23.42, 13.20))
    holes = []
    for x, y in feet:
        # Seat low-head fasteners below the outer surface and bridge the counterbore.
        holes.extend(
            [
                cyl(x, y, -0.2, 2.825, 2.0),
                cyl(x, y, 1.7, 1.525, 4.0),
                b(x, y, 1.74, 3.05, 5.65, 0.26) ^ cyl(x, y, 1.7, 2.825, 0.4),
                b(x, y, 1.98, 3.05, 3.05, 0.22),
            ]
        )
    return union(parts) - union(holes)


def export(o, name):
    mesh = o.to_mesh()
    a = trimesh.Trimesh(mesh.vert_properties[:, :3], mesh.tri_verts, process=True)
    print(
        name,
        o.status(),
        a.is_volume,
        len(o.decompose()),
        np.round(a.extents, 3),
        round(o.volume()),
    )
    assert a.is_volume and len(o.decompose()) == 1 and abs(a.bounds[0, 2]) < 1e-4
    a.export(name + ".stl")


if __name__ == "__main__":
    A = body(float(sys.argv[1]) if len(sys.argv) > 1 else 3.15)
    B = lid()
    export(A.translate((0, 0, -table)), "T4-Body")
    export(B, "T4-Cover")
