# 0003. In-Repo Enclosure CAD/Print Files and KiCad/FreeCAD Hardware Sources

- **Status:** accepted
- **Date:** 2026-11-19
- **Commits:** `c58db04`, `6129554`, `3574037`, `6c34c9b`

## Context and Problem Statement

PVS is a physical handheld/desktop hardware instrument combining a custom PCB, Raspberry Pi Pico, dual potentiometers, 128×64 OLED, 1/4" audio jack, and a 4×4 matrix keypad housed in a Hammond 1590BB-sized enclosure. Builders need reproducible mechanical and electrical design files—supporting both the original membrane keypad and a rear-mounted hard-plastic mechanical 4×4 keypad—synchronized with firmware pinouts and hardware documentation.

## Decision Drivers

- Keep PCB schematics, layout, mechanical CAD, and print-ready files versioned alongside the firmware that defines the pinouts and physical UI.
- Support standard, readily available enclosure geometry (Hammond 1590BB footprint and metal lid compatibility) for both FDM 3D printing and machined/cast enclosures.
- Support both membrane and rear-mounted mechanical 4×4 keypads without breaking the original membrane build files.
- Keep local CAD backup/history clutter out of git commits.

## Considered Options

- Version editable CAD (OpenSCAD, FreeCAD, STEP), ready-to-print artifacts (STL, 3MF, G-code), and KiCad 10 PCB sources together in `Enclosure/` and `hardware/`
- Host hardware and enclosure files in a separate repository
- Store only parametric OpenSCAD/KiCad source files without exported STEP/STL/3MF artifacts

## Decision Outcome

Chosen option: **Version editable CAD (OpenSCAD, FreeCAD, STEP), ready-to-print artifacts (STL, 3MF, G-code), and KiCad 10 PCB sources together in `Enclosure/` and `hardware/`**, because builders can either modify designs parametrically or print/order immediately from a single checked-out repository whose hardware matches the firmware revision.

Key elements established across `c58db04`, `6129554`, `3574037`, and `6c34c9b`:
- **Hammond 1590BB-compatible enclosure (`Enclosure/`):** Straight-wall editable OpenSCAD designs (`1590BB.scad`, `1590BB-mechanical.scad`), Hammond 1590BB-based STL bodies/lids with stepped corner posts (`Ø5.6 mm × 3 mm`) for metal-lid lap-joint clearance, full colored STEP assemblies, and sliced 3MF/G-code files.
- **Two keypad enclosure variants:** Original external membrane-keypad body preserved unchanged alongside a dedicated mechanical 4×4 keypad variant (caliper-verified SZHJW / Adafruit 3844 model with internal flange and `4× M2×8 mm` panel mounts).
- **PCB and mechanical source (`hardware/`):** KiCad 10 schematic, PCB layout, local symbol/footprint libraries, STEP 3D models, EasyEDA archive, and FreeCAD `.FCStd` assemblies, with `.gitignore` excluding FreeCAD `.FCBak` backups and KiCad local state (`.history`, `.kicad_prl`).

### Consequences

- Good, because firmware pin assignments (`include/pvs_config.h`), PCB wiring (`hardware/`), enclosure cutouts (`Enclosure/`), and user guide diagrams stay version-locked in one repo.
- Good, because builders without OpenSCAD, FreeCAD, or slicers can directly print STLs/3MFs or inspect STEP assemblies.
- Bad, because binary CAD/STL/3MF/G-code assets increase git repository size and produce non-text diffs.
- Neutral / follow-up: Keep local CAD lockfiles (e.g., `~PVS.kicad_pro.lck`) and slicer temp files untracked; note physical fit verification status explicitly in `Enclosure/README.md`.

## Pros and Cons of the Options

### All hardware sources + print/assembly exports in-repo (`Enclosure/`, `hardware/`)

| Pros | Cons |
| --- | --- |
| Single source of truth linking firmware, PCB, and mechanical revisions | Larger git repository footprint due to STEP/STL/3MF/G-code binaries |
| Immediate printability for makers without CAD toolchains | Exported STL/3MF/G-code files must be kept in sync when `.scad`/PCB changes |
| Easy to maintain parallel membrane and mechanical keypad variants | Binary merge conflicts cannot be resolved automatically |

### Separate hardware repository

| Pros | Cons |
| --- | --- |
| Keeps firmware repo small and text-focused | Harder to correlate firmware pinout/UI changes with hardware revisions |
| Independent release cadence | Extra friction for contributors and builders |

### Source-only CAD (no STEP/STL/3MF/G-code)

| Pros | Cons |
| --- | --- |
| Smaller repo size and clean diffs | Builders must install OpenSCAD/FreeCAD/KiCad and match exact versions to print |
| No risk of stale exported meshes | Harder to preview assemblies directly on GitHub |

## More Information

- [Enclosure/README.md](../../Enclosure/README.md)
- [include/pvs_config.h](../../include/pvs_config.h)
- [.gitignore](../../.gitignore)
