# Round tabletop enclosure

The T3 enclosure fits around the Seeed Round Display v1.1 and XIAO ESP32-S3. The cylinder measures 50.4 mm across and 31.85 mm high. The bezel and body print separately on a single-nozzle printer.

**Physical fit is untested.** The digital model includes the USB plug, switch, antenna and battery envelope. It excludes flexible leads, fasteners, solder variation and material shrinkage.

| Assembled | Internal layout | Exploded |
| --- | --- | --- |
| ![T3 with the USB opening on the right](enclosure/preview-closed.png) | ![The display rests on three supports above the battery](enclosure/preview-inside.png) | <img src="enclosure/preview-open.png" alt="The six layers of the assembly" height="225"> |

[Print and assembly guide](enclosure/Print-and-assembly.pdf) · [Offline 3D viewer](enclosure/Viewer.html) · [OpenSCAD source](enclosure/Round-T3.scad)

Open the viewer locally in a WebGL browser. Select **Exploded** to see the assembly order. The viewer includes [Three.js](https://threejs.org/) and its MIT license.

## Print the enclosure

Use one of each STL at 100% scale in the supplied orientation.

| File | Material | Orientation |
| --- | --- | --- |
| [01-Body.stl](enclosure/White-PLA/01-Body.stl) | White PLA | Front rim on the bed |
| [02-Bezel.stl](enclosure/Black-ASA/02-Bezel.stl) | Black ASA | Wider flange on the bed |
| [03-Carrier.stl](enclosure/White-PLA/03-Carrier.stl) | White PLA | Three cups facing up |
| [04-Base.stl](enclosure/White-PLA/04-Base.stl) | White PLA | Battery guides facing up |

Align the bezel cutouts with the three screw mounts. Insert the bezel from below, narrow face first. The flange rests behind the white lip. Check that the carrier seats on the three brass posts and the base closes without force.

The optional battery space uses a measured 802540 pack, 42.74 × 24.86 × 7.53 mm with a 47.14 mm diagonal. Check your own wrapped pack and wire exit. For a dry fit, export the `dummy` part from OpenSCAD. Never press the cell into place. The dimensions in the [guide](enclosure/Print-and-assembly.pdf) describe mechanical fit only. Follow the [Round Display documentation](https://wiki.seeedstudio.com/get_start_round_display/) for the board.

## Rebuild and check

The model uses millimetres. To regenerate one part from this directory, use the following command.

```sh
openscad --export-format binstl -o enclosure/White-PLA/01-Body.stl -D 'part="body"' enclosure/Round-T3.scad
```

Use `bezel`, `carrier` or `base` for the other print exports. The viewer, previews and assembly guide are snapshots of T3.

Run [check.py](enclosure/check.py) with OpenSCAD on the path and Python packages `numpy`, `trimesh` and `manifold3d` installed.

```sh
python enclosure/check.py
```

Use `--openscad PATH` to specify the executable. The check compares the four STL volumes with fresh CAD exports and samples assembly and plug insertion every 0.25 mm.
