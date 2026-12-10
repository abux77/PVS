# PVS enclosure

The Hammond-based print files are
[PVS-Hammond-1590BB-body.stl](PVS-Hammond-1590BB-body.stl) and
[PVS-Hammond-1590BB-lid.stl](PVS-Hammond-1590BB-lid.stl).
The [STEP assembly](PVS-enclosure-assembly.step) uses Hammond's 1590BB
cast body, lid, and cover screws as the reference for the Tayda case.
The modified body includes the PVS cutouts, PCB, externally mounted
keypad, and panel-mount audio jack. Hammond's model was retrieved from
the [public enclosure CAD mirror](https://github.com/whbeers/enclosure_kicad_footprints/blob/e59b04e1130962d179eb39395b5c85b11a5789ce/Enclosures.pretty/1590BB.stp).
The [editable OpenSCAD design](1590BB.scad) uses the 119.5 × 94 × 34 mm
envelope from the [Hammond 1590BB drawing](https://www.hammfg.com/files/parts/pdf/1590BB.pdf)
and renders a straight-wall body and lid with a matching screw pattern.

Set `part` to `body` or `lid`, render, and export each as an STL. Both parts
sit flat on the build plate. The body matches the Hammond 1590BB rim geometry
(`119.5 × 94 mm`, `R5.5 mm` corners, `2.25 mm` walls, `30 mm` body height,
`109.5 × 84 mm` screw centers, and Hammond-style corner posts stepped to
`Ø5.6 mm` in the top `3 mm` to clear a metal Hammond 1590BB lid's `2 mm`
lap-joint lip). The lid uses `Ø4.0 mm` clearance holes and the body uses
`Ø3.7 × 3 mm` counterbored `11 mm` pilot holes sized for Hammond `#6-32 × 1/2"`
cover screws (adjustable for M3 screws and filament tolerances).

Viewed from outside with the USB wall at the top, the two Ø10 mm pot
holes are 35 mm left of center and 17.965 mm and 63.685 mm down from the
PCB edge. The PCB edge is positioned 1 mm inside the USB wall. The
rectangular USB opening is 13.56 × 8.94 mm, including 3 mm clearance per
side around the STEP model's USB shell. Its height starts from the pot
bushings seated against the inside face of the control panel and is shifted
1 mm closer to the control panel.

The Ø10 mm audio hole is on the USB wall, 35 mm right of center and
17 mm from the outside face of the control panel. The
[Tayda A-7911 model](Tayda-A-7911-CK635178.step) is a fit model of the
Tuozhi CK635178 based on the supplier drawing and product photo. It
uses the drawing's 3/8-32 bushing and 15.6 mm square housing envelope.
The nut and washer geometry are estimated, and the bushing has a
smooth thread envelope. The model clears the panel and the other
modeled parts. [Tayda product page](https://www.taydaelectronics.com/6-35mm-1-4-stereo-phone-jack-3-pins.html) · [Mechanical drawing](https://www.taydaelectronics.com/datasheets/files/CK635178.pdf)

Both the straight-wall OpenSCAD design and the Hammond-based assembly use the
stock Hammond 1590BB `109.5 × 84 mm` screw pattern, matching `1590BB.scad`
panel cutout positions (`pcb_usb_edge_y = -43.75 mm`, `usb_z_offset = -1 mm`
relative to each model's floor thickness), `Ø5.6 mm × 3 mm` top corner-post
relief so a metal Hammond 1590BB lid's `2 mm` lip drops on cleanly on FDM
prints, and `#6-32` FDM screw holes (`Ø2.9 mm` pilot, `Ø3.7 × 3 mm`
counterbore). The Hammond assembly's audio jack and hole follow the `2.5°`
tapered wall angle.

The OLED window is 22.99 × 13.50 mm, centered over the visible display
area in the KiCad model. The keypad sits on the outside of the control
panel, 4 mm from the top and right edges. The 24 × 4 mm cable slot is
shifted 5 mm left of the keypad's horizontal center and centered vertically
on the keypad's bottom edge (6 mm further down than the earlier inset
position, clear of the PCB). The STEP assembly shows the ribbon through the
slot as a simplified shape.

The body and lid export as closed meshes. Physical fit remains
unverified, including OLED viewing depth, keypad connector passage,
the jack body, and USB cable-plug clearance.

## Mechanical 4×4 keypad variant

![PVS mechanical 4×4 keypad enclosure assembly](PVS-enclosure-mechanical-assembly.png)

A separate enclosure variant fits the rear-mounted hard-plastic 4×4 matrix
keypad (SZHJW / Adafruit 3844, caliper-verified `65.0 × 64.0 × 3.0 mm` flange,
`59.7 × 56.7 mm` raised bezel to `8.0 mm`, `10.1 mm` total keycap height,
`50.0 × 5.0 mm` bottom PCB tab) while leaving the membrane-keypad files
unchanged:

- [PVS-Hammond-1590BB-mechanical-body.stl](PVS-Hammond-1590BB-mechanical-body.stl) —
  ready-to-print Hammond 1590BB-based body (uses the same
  [PVS-Hammond-1590BB-lid.stl](PVS-Hammond-1590BB-lid.stl) or a metal Hammond
  1590BB lid)
- [1590BB-mechanical.scad](1590BB-mechanical.scad) — editable straight-wall
  OpenSCAD design (set `show_keypad = true` to preview
  [Keypad-4x4-Plastic.stl](Keypad-4x4-Plastic.stl) seated inside)
- [PVS-enclosure-mechanical-assembly.step](PVS-enclosure-mechanical-assembly.step) —
  full colored STEP assembly including the mechanical keypad and `4× M2×8 mm`
  mounting hardware
- [Keypad-4x4-Plastic.step](Keypad-4x4-Plastic.step),
  [Keypad-4x4-Plastic.stl](Keypad-4x4-Plastic.stl), and
  [Keypad-4x4-Plastic.scad](Keypad-4x4-Plastic.scad) — standalone caliper-verified
  3D model of the keypad

The keypad mounts from inside the enclosure centered at `X = +20.0 mm, Y = 0.0 mm`
with its flange seated flat against the inside face of the front panel. The
rounded bezel cutout (`60.3 × 57.3 mm`, `R4.3 mm`, `+0.3 mm/side` FDM clearance)
lets the bezel protrude `2.75 mm` (`2.20 mm` in the `2.8 mm`-floor OpenSCAD
body) and the keycaps `4.85 mm` (`4.30 mm` in OpenSCAD), keeping the green PCB
and 10-hole solder tab hidden inside the open cavity below the PVS PCB. Four
`Ø2.3 mm` through-panel holes on `60.2 × 59.3 mm` centers accept `M2×8 mm`
button-head/pan-head screws with M2 nuts on the back of the keypad flange
(verified clear of the Raspberry Pi Pico, audio jack, OLED, PVS PCB, and
corner posts).
