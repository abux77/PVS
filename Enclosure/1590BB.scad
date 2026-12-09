// Hammond 1590BB-compatible FDM enclosure. Dimensions in millimeters.
part = "both"; // [both,body,lid]

length = 119.5;
width = 94;
assembled_height = 34;
corner_radius = 5.5;  // Matches Hammond 1590BB rim and metal lid outer corner radius.
wall = 2.25;          // Matches Hammond 1590BB rim wall for lid lap-joint clearance.
floor_thickness = 2.8;
lid_thickness = 4;    // Matches Hammond 1590BB 4 mm lid (30 mm body height).

boss_inset = 5;       // Matches Hammond 1590BB 109.5 x 84 mm cover screw centers.
boss_lip_diameter = 5.6;          // Upper corner-post diameter; clears metal Hammond lid lip on FDM.
boss_lip_depth = 3;               // Clears Hammond 1590BB 2 mm lid lip with 1 mm vertical margin.
boss_diameter = 6.6;              // Lower corner-post diameter below lid lip for screw engagement.
boss_wall_fillet = 1;             // Concave fillet blending corner posts into inner walls.
pilot_diameter = 2.9;             // #6-32 UNC pilot for FDM (use 2.6-2.7 for M3 screws).
pilot_depth = 11;                 // Matches Hammond 1590BB 11 mm hole depth for #6-32 x 1/2" screws.
pilot_counterbore_diameter = 3.7; // Matches Hammond 3.5 mm counterbore (+0.2 mm FDM) to prevent lip bulge.
pilot_counterbore_depth = 3;      // Keeps screw threads below the lid-lip clearance zone.
lid_clearance_diameter = 4;       // Matches Hammond 1590BB 4 mm lid holes (fits #6-32 and M3).
layout_gap = 8;

pot_diameter = 10;
pot_x = -35;
pcb_usb_edge_gap = 1;
// From the PCB's USB edge to each shaft center, measured in the STEP assembly.
pot_distances = [17.965, 63.685];

// OLED window width from the KiCad visible glass (+0.3 mm/side); height tuned to 13.5 mm.
oled_window_width = 22.99;
oled_window_height = 13.5;
oled_distance = 41.724;

// The keypad ribbon slot sits centered on the keypad's bottom edge, shifted 5 mm left.
keypad_margin = 4;
keypad_width = 63.5;
keypad_height = 76.2;
keypad_slot_width = 24;
keypad_slot_height = 4;
keypad_slot_x_offset = -5;
keypad_slot_y_offset = 0;

usb_clearance = 3;
usb_port_width = 7.558;
usb_port_height = 2.940;
usb_x_from_pots = 35.941;
// STEP heights relative to the same datum. Seat the pot bushings at the
// inside of the control panel to determine the PCB's height, then shift
// the USB cutout closer to the control panel by usb_z_offset.
pot_bushing_start = 12.4;
usb_port_center_height = 3.855;
usb_z_offset = -1;

audio_diameter = 10;
audio_x = 35;

$fn = 64;

body_height = assembled_height - lid_thickness;
overlap = 0.02;
// The body prints with the outside of the control panel on the build plate.
usb_wall_y = -width / 2;
pcb_usb_edge_y = usb_wall_y + wall + pcb_usb_edge_gap;
usb_center_z = floor_thickness + pot_bushing_start - usb_port_center_height + usb_z_offset;
keypad_center_x = length / 2 - keypad_margin - keypad_width / 2;
keypad_bottom_y = usb_wall_y + keypad_margin + keypad_height;
keypad_slot_x = keypad_center_x + keypad_slot_x_offset;
keypad_slot_y = keypad_bottom_y + keypad_slot_y_offset;

module rounded_rectangle(x, y, radius) {
    offset(r = radius)
        square([x - 2 * radius, y - 2 * radius], center = true);
}

module screw_positions() {
    for (side_x = [-1, 1], side_y = [-1, 1])
        translate([side_x * (length / 2 - boss_inset),
                   side_y * (width / 2 - boss_inset)])
            children();
}

// Hammond-style corner posts fused into the outer walls, with the inward corner
// rounded around the screw axis rather than a freestanding cylinder.
module corner_posts_2d(diameter) {
    r = diameter / 2;
    boss_x = length / 2 - boss_inset;
    boss_y = width / 2 - boss_inset;
    for (side_x = [-1, 1], side_y = [-1, 1])
        hull() {
            translate([side_x * boss_x, side_y * boss_y])
                circle(r = r);
            translate([side_x * (length / 2), side_y * boss_y])
                circle(r = r);
            translate([side_x * boss_x, side_y * (width / 2)])
                circle(r = r);
            translate([side_x * (length / 2), side_y * (width / 2)])
                circle(r = r);
        }
}

module inner_cavity_2d(post_diameter) {
    offset(r = boss_wall_fillet)
        offset(r = -boss_wall_fillet)
            difference() {
                square([length - 2 * wall, width - 2 * wall], center = true);
                corner_posts_2d(post_diameter);
            }
}

module panel_openings() {
    for (distance = pot_distances)
        translate([pot_x, pcb_usb_edge_y + distance, -overlap])
            cylinder(h = floor_thickness + 2 * overlap, d = pot_diameter);

    translate([pot_x - oled_window_width / 2,
               pcb_usb_edge_y + oled_distance - oled_window_height / 2, -overlap])
        cube([oled_window_width, oled_window_height, floor_thickness + 2 * overlap]);

    translate([keypad_slot_x - keypad_slot_width / 2,
               keypad_slot_y - keypad_slot_height / 2, -overlap])
        cube([keypad_slot_width, keypad_slot_height, floor_thickness + 2 * overlap]);

    translate([pot_x + usb_x_from_pots, usb_wall_y + wall / 2, usb_center_z])
        cube([usb_port_width + 2 * usb_clearance, wall + 2 * overlap,
              usb_port_height + 2 * usb_clearance], center = true);

    translate([audio_x, usb_wall_y + wall / 2, assembled_height / 2])
        rotate([90, 0, 0])
            cylinder(h = wall + 2 * overlap, d = audio_diameter, center = true);
}

module body() {
    lip_step_z = body_height - boss_lip_depth;
    difference() {
        linear_extrude(height = body_height)
            rounded_rectangle(length, width, corner_radius);

        // Lower interior cavity with thicker corner posts for thread engagement.
        translate([0, 0, floor_thickness])
            linear_extrude(height = lip_step_z - floor_thickness + overlap)
                inner_cavity_2d(boss_diameter);

        // Upper interior cavity matching Hammond 1590BB corner-post clearance for the metal lid lip.
        translate([0, 0, lip_step_z])
            linear_extrude(height = boss_lip_depth + overlap)
                inner_cavity_2d(boss_lip_diameter);

        screw_positions() {
            translate([0, 0, body_height - pilot_depth])
                cylinder(h = pilot_depth + overlap, d = pilot_diameter);
            if (pilot_counterbore_depth > 0)
                translate([0, 0, body_height - pilot_counterbore_depth])
                    cylinder(h = pilot_counterbore_depth + overlap,
                             d = pilot_counterbore_diameter);
        }

        panel_openings();
    }
}

module lid() {
    difference() {
        linear_extrude(height = lid_thickness)
            rounded_rectangle(length, width, corner_radius);
        screw_positions()
            translate([0, 0, -overlap])
                cylinder(h = lid_thickness + 2 * overlap, d = lid_clearance_diameter);
    }
}

if (part == "body") {
    body();
} else if (part == "lid") {
    lid();
} else if (part == "both") {
    body();
    translate([length + layout_gap, 0, 0]) lid();
} else {
    assert(false, "Select body, lid, or both.");
}
