# Round tabletop enclosure · T4 R4

**Mechanically validated on two assembled switches.** Both units worked with the white PLA body and recessed cover. The display fit, USB-C access, antenna route, inserts and cover worked together.

**Known finish issue.** Some loose filament strands remained on supported undersides after support removal. They did not affect operation. [R4.1 is an unvalidated slicer proposal](https://github.com/tineira/hue-round-switch/issues/43). All files here are R4.

![White enclosure with round glass and rear USB-C opening](Assembled.png)

## Choose your files

- **For most printers**, start with the [OrcaSlicer project](T4R4USB.3mf). Select your printer and filament, check the support preview and slice both parts.
- **For other slicers**, download the [body](T4-Body.stl) and [cover](T4-Cover.stl). Both use millimeters and sit in print orientation. The STL files omit support blockers and slicer settings.
- **Printer-specific archive** — [T4R4USB.gcode](T4R4USB.gcode) contains both parts for the Ender-3 V2 Neo 0.4 Ruby profile. It uses automatic bed probing (G29). Check the machine, firmware, probe and material before use. If anything differs, slice the project for your printer.
- Download the [offline viewer](T4-R4-Viewer.html) and open it in a browser. Rotate the model or select **Open base**, **Section** or **Exploded**. The electronics are simplified. Wires and supports are omitted.

## Fit and hardware

The body measures Ø52 × 30.48 mm. The integral shelf supports the display from below. The cover sits 0.20 mm inside the bottom edge, with 0.30 mm radial clearance.

| Item | R4 reference |
| --- | --- |
| Display | Seeed Studio Round Display for XIAO v1.1 with XIAO ESP32-S3. Glass Ø43 mm, rim opening Ø43.30 mm |
| Battery | 802540, 3.7 V, 800 mAh. Measured wrapped pack 42.74 × 24.86 × 7.53 mm with rounded corners and 47.14 mm measured diagonal |
| Antenna | Flexible strip, 37.7 × 18 mm |
| USB-C | Rear opening 13.6 × 7.2 mm |
| Display screws | 3 × M2 × 6 mm, through 4 mm of plastic into the display spacers |
| Heat-set inserts | 4 × M2.5, Ø3.45 mm at the widest point, 3.10 mm long. Pilot Ø3.15 mm |
| Cover screws | 4 × M2.5 × 8 mm, low profile. Modeled head limit Ø5.2 × 1.5 mm |

Measure screw length under the head. Check the actual pack outline and insert dimensions before assembly. Use the matching R4 body and cover.

## Tested print

OrcaSlicer 2.5.4 estimated **2 h 42 min 30 s** and **23.65 g** for both parts. The profile uses white PLA, a 0.4 mm nozzle, 220 °C nozzle temperature and a 55 °C bed.

- Use four walls and a nominal 0.20 mm layer height. The project includes variable layers near the rim.
- Orient the USB-C opening toward the back of the bed. The outer wall uses a rear scarf seam with a 16 mm minimum length.
- Keep 0.30 mm top and bottom support gaps. Use two top interface layers at 0.35 mm spacing.
- Look for four separate sections under the shelf and one narrow support centered in the USB-C opening. The switch relief, screw holes and cover stay clear.

## Remove supports and assemble

1. Let both parts cool. Remove the brim. Pull each shelf support out from the central cross-shaped gap. Avoid prying against the shelf.
2. Grip the narrow USB-C support with small pliers. Pull it outward without levering against the rim. Trim loose strands before fitting electronics.
3. Check the empty cover fit with the two broad rails facing inward. The rails meet the flat seats in the body.
4. With all electronics removed, install the four inserts from below. Seat them flush. Let them cool and check the threads.
5. Set the display power switch to ON before installation. The internal relief hides the switch after assembly.
6. Pass the connected battery edge-first through the shelf slot. Route its wires through the adjoining relief. Guide the flexible antenna along the curved wall opening.
7. Align the USB-C port with the tunnel. Lower the display from above. Stop if the switch catches. Keep the battery clear of the screw holes.
8. Fit the three M2 screws from below. Check that the glass sits evenly and the USB-C plug fits.
9. Place the pack between the rails. Check that no wire is trapped. The cover must seat without pressure on the pack.
10. Install the four M2.5 screws. If the cover resists, reopen it and check clearance before tightening.

| Underside | Section through the cover screws |
| --- | --- |
| ![Recessed cover and four screws](Underside.png) | ![Section showing inserts, cover rails and battery](Section.png) |

## Rebuild the geometry

[build.py](build.py) generates both STL files in the current directory and checks that each mesh is one closed solid on the print bed. Run from this folder in a fresh Python environment. Use a separate output directory to preserve the reference files.

```sh
python -m pip install -r requirements.txt
mkdir rebuilt
cd rebuilt
python ../build.py
```

The expected body bounds are 52 × 52 × 30.48 mm. The cover bounds are 47.4 × 47.4 × 5 mm. The script only rebuilds the geometry. Re-slice any modified parts.

## License

The design files here are [CERN-OHL-P-2.0](../../LICENSE). [build.py](build.py) is software and stays [MIT](../../../LICENSE), like the rest of this repository.
