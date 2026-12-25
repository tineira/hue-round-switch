# Round tabletop enclosure · T4 R4.1

**Previous profile, validated on a physical print.** For new prints, use [R4.2](../T4-R4.2/) with the relocated antenna slot. The finish was good. The supports took some effort to remove and came out successfully. R4.1 keeps the [R4 geometry](../T4-R4/) and changes three support settings.

![White tabletop switch with recessed USB-C opening](../T4-R4/Assembled.png)

## Print both parts

- **Start with the [OrcaSlicer project](T4R41.3mf).** Select your printer and filament. Check the support layout before slicing.
- **For the tested Ender-3 V2 Neo 0.4 Ruby setup**, [T4R41.gcode](T4R41.gcode) contains both parts and uses automatic bed probing (G29). If your printer, firmware, probe or material differs, slice the project for your setup.
- **For other slicers**, use the [body STL](../T4-R4/T4-Body.stl) and [cover STL](../T4-R4/T4-Cover.stl). Both are in millimeters and in print orientation. STL files omit support settings and blockers.

Git LFS stores the print files. After cloning with Git LFS installed, run `git lfs pull` to download them.

OrcaSlicer 2.5.4 estimated **2 h 43 min 15 s** and **23.74 g** for both parts. The tested profile uses white PLA, a 0.4 mm nozzle at 220 °C, a 55 °C bed and four walls.

## Support settings

| OrcaSlicer setting | R4.1 | Previous R4 |
| --- | ---: | ---: |
| Top Z distance | 0.25 mm | 0.30 mm |
| Top interface layers | 3 | 2 |
| Top interface spacing | 0.25 mm | 0.35 mm |

The bottom Z distance remains 0.30 mm. The sliced top gap is 0.25 mm under both the shelf and the USB-C roof. The project retains variable layer heights and a rear scarf seam.

In the preview, check for four separate support sections under the shelf and one narrow support in the USB-C opening. The switch relief, screw holes and cover stay clear.

## Assembly

Use the [hardware list](../T4-R4/#fit-and-hardware) and [support removal and assembly instructions](../T4-R4/#remove-supports-and-assemble). Work from the center gap, one section at a time. Avoid prying against the shelf or the USB-C rim.

The [offline viewer](../T4-R4/T4-R4-Viewer.html), [section view](../T4-R4/Section.png) and [geometry generator](../T4-R4/#rebuild-the-geometry) use the shared R4 parts. The viewer omits supports.

See [#43](https://github.com/tineira/hue-round-switch/issues/43) for the print trial. The design files use [CERN-OHL-P-2.0](../../LICENSE).
