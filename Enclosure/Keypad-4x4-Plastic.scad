// 4x4 Hard-Plastic Matrix Keypad fit model (SZHJW AliExpress / Adafruit 3844).
// Overall envelope: 65.0 x 69.0 x 10.1 mm (caliper-verified dimensions in mm).
// Coordinate origin: centered on the black housing in X/Y, Z=0 at rear face.

flange_w = 65.0;
flange_h = 64.0;
flange_r = 1.5;
flange_t = 3.0;

notch_w = 6.3;
notch_d = 3.2;

hole_dx = 60.2;
hole_dy = 59.3;
hole_d = 2.5;

bezel_w = 59.7;
bezel_h = 56.7;
bezel_r = 4.0;
bezel_z0 = flange_t;
bezel_z1 = 8.0;

key_px = 14.0;
key_py = 13.0;
pocket_w = 9.6;
pocket_h = 8.2;
pocket_r = 0.8;
pocket_depth = 2.0;

key_base_w = 9.0;
key_base_h = 7.6;
key_base_r = 0.7;
key_top_w = 8.0;
key_top_h = 6.6;
key_top_r = 0.6;
key_z0 = bezel_z1 - pocket_depth - 0.2;
key_z1 = 10.1;

pcb_t = 1.6;
pcb_w = 64.0;
pcb_h = 63.0;
corner_cut = 5.4;
tab_w = 50.0;
tab_protrusion = 5.0; // 64.0 + 5.0 = 69.0 mm overall length.
pad_count = 10;       // 8 active matrix pins + 2 outer mechanical anchor pads.
pad_pitch = 2.54;
pad_drill_d = 1.0;
pad_od = 1.85;
pad_y = -flange_h / 2 - tab_protrusion + 2.2;

show_legends = true;
$fn = 32;

labels = [
    ["1", "2", "3", "A"],
    ["4", "5", "6", "B"],
    ["7", "8", "9", "C"],
    ["*", "0", "#", "D"]
];

module rounded_rect(w, h, r) {
    offset(r = r)
        square([w - 2 * r, h - 2 * r], center = true);
}

module housing() {
    difference() {
        union() {
            linear_extrude(height = flange_t)
                rounded_rect(flange_w, flange_h, flange_r);
            // Raised beveled key bezel.
            hull() {
                translate([0, 0, bezel_z0])
                    linear_extrude(height = 0.01)
                        rounded_rect(bezel_w, bezel_h, bezel_r);
                translate([0, 0, bezel_z1 - 0.6])
                    linear_extrude(height = 0.01)
                        rounded_rect(bezel_w - 0.8, bezel_h - 0.8, bezel_r - 0.4);
                translate([0, 0, bezel_z1 - 0.01])
                    linear_extrude(height = 0.01)
                        rounded_rect(bezel_w - 2.0, bezel_h - 2.0, bezel_r - 1.0);
            }
        }
        // Top alignment notch.
        translate([-notch_w / 2, flange_h / 2 - notch_d, -0.5])
            cube([notch_w, notch_d + 1, flange_t + 1]);
        // 4 corner mounting holes.
        for (sx = [-1, 1], sy = [-1, 1])
            translate([sx * hole_dx / 2, sy * hole_dy / 2, -0.5])
                cylinder(h = flange_t + 1, d = hole_d);
        // Rear PCB recess.
        difference() {
            translate([-(pcb_w + 0.3) / 2, -(pcb_h + 0.3) / 2, -0.05])
                cube([pcb_w + 0.3, pcb_h + 0.3, pcb_t + 0.05]);
            for (sx = [-1, 1], sy = [-1, 1])
                translate([sx * (flange_w / 2) - (sx > 0 ? corner_cut + 0.4 : 0),
                           sy * (flange_h / 2) - (sy > 0 ? corner_cut + 0.4 : 0), -0.2])
                    cube([corner_cut + 0.4, corner_cut + 0.4, pcb_t + 0.5]);
        }
        // Bottom slot for protruding PCB tab.
        translate([-(tab_w + 0.4) / 2, -flange_h / 2 - 1, -0.05])
            cube([tab_w + 0.4, 6, pcb_t + 0.05]);
        // 16 keycap pockets.
        for (r = [0:3], c = [0:3])
            translate([(c - 1.5) * key_px, (1.5 - r) * key_py, bezel_z1 - pocket_depth])
                linear_extrude(height = pocket_depth + 0.5)
                    rounded_rect(pocket_w, pocket_h, pocket_r);
    }
}

module keycaps() {
    for (r = [0:3], c = [0:3])
        translate([(c - 1.5) * key_px, (1.5 - r) * key_py, 0])
            hull() {
                translate([0, 0, key_z0])
                    linear_extrude(height = 0.01)
                        rounded_rect(key_base_w, key_base_h, key_base_r);
                translate([0, 0, key_z1 - 0.35])
                    linear_extrude(height = 0.01)
                        rounded_rect(key_top_w + 0.4, key_top_h + 0.4, key_top_r + 0.1);
                translate([0, 0, key_z1 - 0.01])
                    linear_extrude(height = 0.01)
                        rounded_rect(key_top_w, key_top_h, key_top_r);
            }
}

module legends() {
    for (r = [0:3], c = [0:3])
        translate([(c - 1.5) * key_px, (1.5 - r) * key_py, key_z1])
            linear_extrude(height = 0.06)
                text(labels[r][c],
                     size = labels[r][c] == "*" ? 4.8 : 3.8,
                     font = "Liberation Sans:style=Bold",
                     halign = "center", valign = "center");
}

module pcb() {
    difference() {
        union() {
            translate([-pcb_w / 2, -pcb_h / 2, 0])
                cube([pcb_w, pcb_h, pcb_t]);
            translate([-tab_w / 2, -flange_h / 2 - tab_protrusion, 0])
                cube([tab_w, tab_protrusion + 2, pcb_t]);
        }
        for (sx = [-1, 1], sy = [-1, 1])
            translate([sx * (flange_w / 2) - (sx > 0 ? corner_cut : 0) - (sx < 0 ? 0.5 : 0),
                       sy * (flange_h / 2) - (sy > 0 ? corner_cut : 0) - (sy < 0 ? 0.5 : 0), -0.5])
                cube([corner_cut + 0.5, corner_cut + 0.5, pcb_t + 1]);
        translate([-notch_w / 2, flange_h / 2 - notch_d, -0.5])
            cube([notch_w, notch_d + 1, pcb_t + 1]);
        for (i = [0 : pad_count - 1])
            translate([(i - (pad_count - 1) / 2) * pad_pitch, pad_y, -0.5])
                cylinder(h = pcb_t + 1, d = pad_drill_d);
    }
}

module pads() {
    for (i = [0 : pad_count - 1])
        translate([(i - (pad_count - 1) / 2) * pad_pitch, pad_y, pcb_t])
            difference() {
                if (i == 0 || i == pad_count - 1)
                    linear_extrude(height = 0.06)
                        rounded_rect(2.3, 1.9, 0.85);
                else
                    cylinder(h = 0.06, d = pad_od);
                translate([0, 0, -0.05])
                    cylinder(h = 0.2, d = pad_drill_d);
            }
}

color([0.18, 0.19, 0.21]) housing();
color([0.10, 0.11, 0.13]) keycaps();
if (show_legends) color([0.96, 0.96, 0.96]) legends();
color([0.14, 0.48, 0.24]) pcb();
color([0.86, 0.70, 0.24]) pads();
