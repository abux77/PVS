# PVS hardware v2.1

Open [PVS.kicad_pro](PVS.kicad_pro) in KiCad 10. The project includes the
editable schematic and PCB, project-local symbol and footprint libraries,
and seven STEP files for the eight placed components. The EasyEDA backup
and its JSON exports are in [source/](source/).

The PCB uses the routing, outline and footprint placements from the partial
KiCad import. The default copper clearance was restored from the EasyEDA
rule (0.152 mm), and the two GND zones were refilled in KiCad. The two
plated mounting tabs of each potentiometer are separately numbered 4 and 5
and marked no-connect in the schematic.

The models use project-relative paths. U3 uses the supplied membrane
keypad model, including the portion that extends past the PCB. U1 uses a
two-pin header to represent the board-side audio connection. The backup
does not specify an off-board jack body or its mounting position.

KiCad 10 reports zero schematic ERC violations, zero schematic-to-PCB
parity issues, and zero unconnected PCB items. The full STEP export includes
all eight footprint references. PCB DRC still reports 84 findings in the
imported layout, including two Pico test pads that fall below the configured
board-edge clearance, along with silkscreen, paste-margin and footprint
library comparison warnings. PCB fabrication and physical fit have not
been verified.
