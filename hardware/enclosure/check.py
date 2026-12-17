"""Check the T3 STL exports, assembled fit and straight insertion paths.

Requires OpenSCAD, numpy, trimesh and manifold3d. Run with --help for options.
The reference solids exclude wires, fasteners and manufacturing variation.
"""

import argparse
from itertools import combinations
from pathlib import Path
import subprocess
import tempfile

import manifold3d as m
import numpy as np
import trimesh


HERE = Path(__file__).resolve().parent
PRINTS = {
    "test-shell": "White-PLA/01-Body.stl",
    "test-bezel": "Black-ASA/02-Bezel.stl",
    "test-deck": "White-PLA/03-Carrier.stl",
    "base": "White-PLA/04-Base.stl",
}
# Assembly order from the open bottom, with the base and battery moving together.
LAYERS = (("test-shell",), ("test-bezel",), ("antenna",), ("glass",),
          ("test-deck",), ("base", "test-battery"))
EPS_MM3 = 0.001


def read_solid(path):
    mesh = trimesh.load_mesh(path)
    if not mesh.is_volume:
        raise ValueError(f"{path.name} is not a closed, oriented volume")
    solid = m.Manifold(m.Mesh(np.array(mesh.vertices, dtype=np.float32),
                              np.array(mesh.faces, dtype=np.uint32)))
    if solid.status() != m.Error.NoError or solid.is_empty():
        raise ValueError(f"{path.name} could not be loaded as a solid")
    return solid


def require_empty(solid, label):
    if solid.status() != m.Error.NoError or solid.volume() > EPS_MM3:
        raise ValueError(f"{label}: {solid.status()}, {solid.volume():.6f} mm^3")


def check_print(name, model):
    export = read_solid(HERE / PRINTS[name])
    if len(export.decompose()) != 1 or abs(export.bounding_box()[2]) > 0.001:
        raise ValueError(f"{name}: expected one part on the print bed")
    if name == "test-shell":
        model = model.rotate((180, 0, 0))
    model = model.translate((0, 0, -model.bounding_box()[2]))
    require_empty(model - export, f"{name} missing material")
    require_empty(export - model, f"{name} extra material")


def render(openscad, name, folder):
    target = folder / f"{name}.stl"
    subprocess.run([openscad, "--export-format", "binstl", "-o", str(target),
                    "-D", f'part="{name}"', str(HERE / "Round-T3.scad")], check=True)
    return read_solid(target)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--openscad", default="openscad", help="OpenSCAD executable")
    args = parser.parse_args()
    parts = {}
    with tempfile.TemporaryDirectory() as folder:
        for name in [n for layer in LAYERS for n in layer] + ["plug"]:
            parts[name] = render(args.openscad, name, Path(folder))
            if name in PRINTS:
                check_print(name, parts[name])

    for a, b in combinations(parts, 2):
        require_empty(parts[a] ^ parts[b], f"assembled {a} / {b}")

    height = parts["test-shell"].bounding_box()[5]
    installed = []
    for layer in LAYERS:
        for name in layer:
            for dz in np.arange(0.25, height, 0.25):
                moving = parts[name].translate((0, 0, -dz))
                for fixed in installed:
                    require_empty(moving ^ parts[fixed], f"{name} / {fixed} at {dz} mm")
        installed.extend(layer)
    for dx in np.arange(0.25, 15.25, 0.25):
        plug = parts["plug"].translate((dx, 0, 0))
        for name in installed:
            require_empty(plug ^ parts[name], f"USB plug / {name} at {dx} mm")
    print("Four STL exports match. No modeled collisions at 0.25 mm steps.")


if __name__ == "__main__":
    main()
