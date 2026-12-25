# T4 R4.2 tabletop enclosure

**Official version for new prints.** The antenna slot now runs behind the two display posts. The solder joint now faces the gap between them. R4.2 keeps the original shafts, flared bases, cover, fasteners and R4.1 support settings.

![Assembled T4 R4.2 enclosure](Assembled.png)

The [CAD check](https://github.com/tineira/hue-round-switch/issues/64) confirmed clearance for a modeled 0.30 mm strip and the original post dimensions. Physical fit of the antenna and cable remains unconfirmed.

## Choose a print

| What you need | OrcaSlicer project | Printer-specific G-code | Estimate for white PLA |
| --- | --- | --- | --- |
| Replace an R4 or R4.1 body and reuse the cover | [Body](T4R42B.3mf) | [T4R42B.gcode](T4R42B.gcode) | 2 h 11 min, 18.99 g |
| Make a complete enclosure | [Body and cover](T4R42.3mf) | [T4R42.gcode](T4R42.gcode) | 2 h 45 min, 23.75 g |

The G-code uses an Ender-3 V2 Neo 0.4 Ruby with automatic bed probing (G29), a 220 °C nozzle and a 55 °C bed. If your setup differs, select your printer and filament in the project and slice again.

For other slicers, download the [body STL](T4-Body.stl) and [cover STL](T4-Cover.stl). The meshes use millimeters. Use the [R4.1 support settings](../T4-R4.1/#support-settings). STL files omit support blockers.

After cloning the repository with Git LFS installed, run `git lfs pull` to get the full files.

## Position the antenna

![Antenna moves from the single post to the gap between the paired posts](Antenna.png)

1. Look into the body from the display side. Keep the USB-C opening on your left.
2. Find the curved slot behind the two posts at the top of the diagram.
3. Guide the flexible strip into the slot. Center the solder joint between the posts, facing inward.
4. Check that the cable clears both screw seats before you lower the display. Stop if the strip catches.

Use the [hardware list](../T4-R4/#fit-and-hardware) and [assembly sequence](../T4-R4/#remove-supports-and-assemble) with the new antenna position shown above.

Download the [offline 3D viewer](T4-R4.2-Viewer.html) and open it in a browser. See the [underside](Underside.png), [open base](Open-base.png), [section](Section.png) and [exploded view](Exploded.png). The antenna and electronics are simplified. The viewer omits the cable, solder joint and print supports.

## Rebuild

Install the [geometry dependencies](../T4-R4/requirements.txt). Create an empty subfolder here. From that subfolder, run `python ../build.py` to start the [generator](build.py). It generates both STL files. Slice any modified parts again.

The design files use [CERN-OHL-P-2.0](../../LICENSE). The generator uses [MIT](../../../LICENSE).
