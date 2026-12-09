/**
 * @file viewer_test.cpp
 * @brief Selections, display edits, commands, picking, frames, objects and
 *        the pointer through the Viewer.
 */

#include "rna_render/viewer.hpp"

#include <cmath>

#include "check.hpp"

using namespace rna_render;

namespace {

/** Unlit 100 x 100 settings: a surface shows exactly its own color. */
auto flat_settings_json() -> std::string {
    Settings settings;
    settings.width = 100;
    settings.height = 100;
    settings.supersample = 1;
    settings.fog = 0.0F;
    settings.lighting = {{0, 0, 1}, 1.0F, 0.0F, 0.0F, 1.0F};
    settings.outline.width_pixels = 0.0F;
    settings.ambient_occlusion.strength = 0.0F;
    settings.background = {255, 255, 255, 255};
    return settings_to_json(settings);
}

auto is_color(const Image& image, int column, int row, Color color) -> bool {
    const std::uint8_t* p =
        &image.rgba[(static_cast<std::size_t>(row) * image.width + column) * 4];
    return p[0] == color.red && p[1] == color.green && p[2] == color.blue;
}

/** Counts the pixels of exactly @p color. */
auto count_pixels(const Image& image, Color color) -> int {
    int count = 0;
    for (int row = 0; row < image.height; ++row) {
        for (int column = 0; column < image.width; ++column) {
            count += is_color(image, column, row, color) ? 1 : 0;
        }
    }
    return count;
}

/** Returns the first pixel of @p color, scanning rows from the top. */
auto first_pixel(const Image& image, Color color) -> Pixel {
    for (int row = 0; row < image.height; ++row) {
        for (int column = 0; column < image.width; ++column) {
            if (is_color(image, column, row, color)) return {column, row};
        }
    }
    return {-1, -1};
}

constexpr Color red = {255, 0, 0, 255};
constexpr Color blue = {0, 0, 255, 255};
constexpr Color white = {255, 255, 255, 255};
constexpr int pixel_count = 100 * 100;

void test_display_edits(const Structure& structure) {
    Settings settings;  // default rules
    Display display = display_from_styles(structure, settings);
    const AtomMask one_residue = Selection("resi 5").select(structure);
    restyle(display, one_residue,
            R"({"stick_radius": 0.75, "tube_radius": 1.5})");
    bool is_resized_only_inside = true;
    for (std::size_t i = 0; i < display.atoms.size(); ++i) {
        for (const std::uint8_t number : display.atoms[i].style) {
            if (number == 0) continue;
            const bool is_resized =
                display.styles[number - 1].tube_radius == 1.5F;
            is_resized_only_inside &= is_resized == (one_residue[i] != 0);
        }
    }
    CHECK(is_resized_only_inside, "only the selection is resized");
    CHECK(testing::rejects(
              [&] { restyle(display, one_residue, R"({"stik": 1})"); }),
          "an unknown size option is rejected");

    const AtomMask everything = Selection("all").select(structure);
    hide(display, everything, std::nullopt);
    show(display, one_residue, Representation::spheres);
    const Scene scene = build_scene(structure, display, settings);
    CHECK_EQUAL(static_cast<int>(scene.spheres.size()),
                count_selected(one_residue),
                "hide everything then show spheres draws just the selection");
    CHECK(scene.spheres.front().atom >= 0, "shapes record their atom");
}

void test_commands(Viewer& viewer) {
    viewer.set_settings_json(flat_settings_json());
    const int phosphorus_count = viewer.count_atoms("name P");
    CHECK_EQUAL(viewer.run("select tips, name P"),
                "selection \"tips\" defined with " +
                    std::to_string(phosphorus_count) + " atoms\n",
                "select reports the count");
    CHECK_EQUAL(viewer.run("count_atoms tips and resi 5"), "1 atoms\n",
                "a named selection is usable in later selections");
    viewer.run("deselect");

    viewer.run("hide everything");
    CHECK_EQUAL(count_pixels(viewer.render(), white), pixel_count,
                "hide everything leaves the background");
    viewer.run("as spheres; color red\n# one residue\n color #0000ff, resi 5");
    const Image& image = viewer.render();
    const int drawn = pixel_count - count_pixels(image, white);
    CHECK(count_pixels(image, blue) > 0, "the selection is recolored");
    CHECK_EQUAL(count_pixels(image, red) + count_pixels(image, blue), drawn,
                "everything drawn is red or blue");

    const Pixel on_blue = first_pixel(image, blue);
    const int atom = viewer.pick(on_blue.column, on_blue.row);
    CHECK(atom >= 0 && viewer.atom_label(atom).find("`5/") != std::string::npos,
          "pick finds an atom of the blue residue: " + viewer.atom_label(atom));
    CHECK_EQUAL(viewer.pick(0, 0), -1, "pick on the background");
    CHECK(!viewer.click(on_blue.column, on_blue.row).empty(),
          "click reports the atom");
    CHECK_EQUAL(viewer.count_atoms("sele"), viewer.count_atoms("resi 5"),
                "a click selects the whole residue");
    viewer.click(on_blue.column, on_blue.row);
    CHECK_EQUAL(viewer.count_atoms("sele"), 0, "a second click takes it out");
    CHECK_EQUAL(viewer.click(0, 0), "", "a click on the background");

    const int sphere_pixels = drawn;
    viewer.run("set sphere_scale, 0.3");
    CHECK(pixel_count - count_pixels(viewer.render(), white) < sphere_pixels,
          "set changes a size");
    viewer.run(
        "set outline.width_pixels, 3; bg_color black; turn y, 90; orient; zoom "
        "resi 5; center; reset");
    CHECK(
        viewer.settings_json().find("\"width_pixels\": 3") != std::string::npos,
        "set reaches nested settings");
    CHECK(viewer.settings_json().find("#000000") != std::string::npos,
          "bg_color");

    for (const char* bad :
         {"sing a song", "show ribbons", "set stick_radius, fat",
          "set fog, 0.5, resi 1", "color mauvish", "select resi, all",
          "zoom chain Q", "turn w, 5", "frame 9", "fetch 1y26", "delete nobody",
          "translate [1, 2], structure", "rotate x, 90, nobody",
          "set pick_level, molecule"}) {
        CHECK(testing::rejects([&] { viewer.run(bad); }),
              std::string("rejected: '") + bad + "'");
    }
}

void test_remove_and_frames(Viewer& viewer, const std::string& text) {
    const int atom_count = viewer.count_atoms("all");
    const int tips_before = viewer.count_atoms("tips");
    const int removed = viewer.remove("resi 5");
    CHECK_EQUAL(viewer.count_atoms("all"), atom_count - removed,
                "remove deletes atoms");
    CHECK_EQUAL(viewer.count_atoms("tips"), tips_before - 1,
                "named selections follow the removal");
    (void)viewer.render();

    viewer.load_structure(text);
    CHECK_EQUAL(viewer.frame_count(), 1, "one model, one frame");
    viewer.add_frames(text);
    CHECK_EQUAL(viewer.frame_count(), 2, "frames are appended");
    viewer.run("frame 2");
    CHECK_EQUAL(viewer.frame(), 1, "commands count frames from 1");
    (void)viewer.render();
}

auto contains(const std::string& text, const std::string& part) -> bool {
    return text.find(part) != std::string::npos;
}

/** Returns the mean position of an object's atoms. */
auto center_of(const Viewer& viewer, const std::string& object_name) -> Vec3 {
    const Structure& structure = viewer.structure();
    const Object& object =
        structure.objects[find_object(structure, object_name)];
    Vec3 sum;
    for (int i = 0; i < object.atom_count; ++i) {
        sum = sum + structure.atoms[object.first_atom + i].position;
    }
    return sum * (1.0F / static_cast<float>(object.atom_count));
}

void test_objects(const std::string& text) {
    Viewer viewer;
    viewer.set_settings_json(flat_settings_json());
    viewer.load_structure(text, "junction");
    const int atom_count = viewer.count_atoms("all");
    (void)viewer.select("tips", "name P");
    CHECK_EQUAL(viewer.add_structure(text, "junction"), "junction_2",
                "a taken name gets a number");
    CHECK_EQUAL(viewer.add_structure(text, "my-file (1).pdb"),
                "my-file__1_.pdb", "a name is made usable in selections");
    CHECK_EQUAL(viewer.count_atoms("my-file__1_.pdb and name P"), 15,
                "and is usable in them");
    CHECK_EQUAL(viewer.add_structure(text, "first"), "first_2",
                "a selection word is not taken as a name");
    CHECK_EQUAL(viewer.count_atoms("all"), 4 * atom_count, "atoms add up");
    CHECK_EQUAL(viewer.count_atoms("junction_2"), atom_count,
                "an object's name selects its atoms");
    CHECK_EQUAL(viewer.count_atoms("tips"), 15,
                "a selection made earlier keeps its atoms");
    CHECK(testing::rejects([&] { (void)viewer.select("junction", "all"); }),
          "a selection cannot take an object's name");
    CHECK(testing::rejects([&] { (void)viewer.add_structure("REMARK\n"); }) &&
              viewer.count_atoms("all") == 4 * atom_count,
          "a file with no atoms adds nothing");

    const std::string summary = viewer.summary_json();
    CHECK(contains(summary, "\"name\": \"my-file__1_.pdb\""),
          "the summary lists each object");
    CHECK(contains(summary, "\"sequence\": \"GGGAAAUCCGGACACCC\""),
          "with the sequence of each chain");
    CHECK(contains(summary,
                   "\"select\": \"object junction_2 and chain '' and "
                   "nucleic\""),
          "and a selection for each row");
    CHECK(contains(summary, "\"selections\": {\"tips\": 15}"),
          "and the named selections");

    viewer.run("disable junction_2 or first_2");
    CHECK(contains(viewer.summary_json(),
                   "\"hidden_atoms\": " + std::to_string(atom_count)),
          "disable is reported");
    viewer.run("as spheres; color red");
    const int drawn_without =
        pixel_count - count_pixels(viewer.render(), white);
    viewer.run("enable");
    CHECK(pixel_count - count_pixels(viewer.render(), white) == drawn_without,
          "identical objects on top of each other cover the same pixels");
    viewer.run("disable; enable junction");
    CHECK_EQUAL(pixel_count - count_pixels(viewer.render(), white),
                drawn_without, "disable and enable take any selection");
    viewer.run("enable");

    // Moving: with an unrotated orthographic view, pixels map to angstroms.
    viewer.run("set projection, orthographic");
    const Vec3 start = center_of(viewer, "junction_2");
    const ImagePoint start_on_image = viewer.project(start);
    viewer.move_object("junction_2", 10.0F, -4.0F);
    const ImagePoint moved_on_image =
        viewer.project(center_of(viewer, "junction_2"));
    CHECK(std::fabs(moved_on_image.column - start_on_image.column - 10.0F) <
                  0.01F &&
              std::fabs(moved_on_image.row - start_on_image.row + 4.0F) < 0.01F,
          "move_object follows the pointer");
    CHECK(length(center_of(viewer, "junction") - start) < 1e-3F,
          "and moves no other object");
    const Vec3 before_turn = center_of(viewer, "junction_2");
    const Vec3 atom_before = viewer.structure().atoms[atom_count].position;
    viewer.run("rotate z, 90, junction_2");
    CHECK(length(center_of(viewer, "junction_2") - before_turn) < 1e-2F,
          "an object turns about its own center");
    const Vec3 arm = atom_before - before_turn;
    const Vec3 turned_arm =
        viewer.structure().atoms[atom_count].position - before_turn;
    CHECK(std::fabs(turned_arm.x + arm.y) < 1e-2F &&
              std::fabs(turned_arm.y - arm.x) < 1e-2F,
          "by the angle given, counter-clockwise on the screen");
    viewer.run("translate [0, 0, 7], junction_2");
    CHECK(std::fabs(center_of(viewer, "junction_2").z - before_turn.z - 7.0F) <
              1e-2F,
          "translate shifts along the screen axes");
    PlacementNumbers placement = viewer.object_placement("junction");
    CHECK(placement[0] == 1.0F && placement[5] == 1.0F && placement[3] == 0.0F,
          "an untouched object sits as its file says");
    placement[3] = 5.0F;
    viewer.set_object_placement("junction", placement);
    CHECK(std::fabs(center_of(viewer, "junction").x - start.x - 5.0F) < 1e-3F &&
              viewer.object_placement("junction")[3] == 5.0F,
          "a placement can be set and read back");
    CHECK(testing::rejects([&] { viewer.move_object("nobody", 1.0F, 1.0F); }),
          "moving an absent object is rejected");

    viewer.run("delete junction_2");
    CHECK_EQUAL(viewer.count_atoms("all"), 3 * atom_count,
                "delete removes an object");
    CHECK(!contains(viewer.summary_json(), "junction_2"),
          "from the summary too");
    CHECK_EQUAL(viewer.count_atoms("tips"), 15, "selections stay aligned");
    viewer.run("delete tips");
    CHECK(testing::rejects([&] { (void)viewer.count_atoms("tips"); }),
          "delete also forgets a selection");

    CHECK_EQUAL(viewer.remove("all"), 3 * atom_count, "everything can go");
    CHECK(contains(viewer.summary_json(), "\"objects\": []"),
          "leaving an empty viewer");
    CHECK_EQUAL(count_pixels(viewer.render(), white), pixel_count,
                "which draws its background");
    CHECK_EQUAL(viewer.add_structure(text, "again"), "again",
                "and takes structures again");
    CHECK(count_pixels(viewer.render(), white) < pixel_count,
          "which are in view");
}

void test_undo(const std::string& text) {
    Viewer viewer;
    viewer.load_structure(text, "left");
    CHECK(!viewer.undo() && !viewer.redo(), "a new viewer has nothing to undo");
    const int atom_count = viewer.count_atoms("all");
    (void)viewer.add_structure(text, "right");
    (void)viewer.remove("left");
    CHECK_EQUAL(viewer.count_atoms("all"), atom_count, "one object is left");
    CHECK(viewer.undo(), "removing can be undone");
    CHECK_EQUAL(viewer.count_atoms("left"), atom_count, "and its atoms return");
    CHECK(viewer.redo(), "and done again");
    CHECK_EQUAL(viewer.structure().objects.size(), std::size_t{1},
                "redo removes it again");
    CHECK(viewer.undo() && viewer.undo(), "undo goes back step by step");
    CHECK_EQUAL(viewer.structure().objects.size(), std::size_t{1},
                "to before the second structure was added");

    const std::string before = viewer.settings_json();
    viewer.run("color red; set stick_radius, 0.9; as sticks; disable resi 1-3");
    viewer.run("translate [5, 0, 0], left");
    const Vec3 moved = viewer.structure().atoms[0].position;
    CHECK(viewer.undo(), "a move by command can be undone");
    CHECK(std::abs(viewer.structure().atoms[0].position.x - moved.x + 5.0F) <
              1e-3F,
          "the object is back where it was");
    viewer.run("undo; undo; undo; undo");
    CHECK(viewer.settings_json() == before, "the settings are as before");
    CHECK(contains(viewer.run("undo"), "nothing to undo"),
          "undo says when there is nothing left");
    viewer.run("color blue");
    CHECK(!viewer.redo(), "a new edit drops what could be redone");
    CHECK(testing::rejects([&] { (void)viewer.run("color no_such_color"); }),
          "a bad edit is rejected");
    CHECK(viewer.undo() && !viewer.undo(), "and leaves no undo point behind");
}

void test_box_selection_and_grid(const std::string& text) {
    Viewer viewer;
    viewer.set_settings_json(flat_settings_json());
    viewer.load_structure(text, "left");
    (void)viewer.add_structure(text, "right");
    viewer.run("set projection, orthographic; translate [60, 0, 0], right");
    viewer.run("as spheres; color red, left; color blue, right; zoom");
    const int atom_count = viewer.count_atoms("left");
    const Settings settings = settings_from_json(viewer.settings_json());
    const int middle = settings.width / 2;

    CHECK_EQUAL(viewer.select_box({0, 0}, {middle, settings.height}),
                atom_count, "a box over the left half takes the left object");
    CHECK_EQUAL(viewer.count_atoms("sele and right"), 0,
                "and none of the right");
    CHECK_EQUAL(
        viewer.select_box({settings.width, settings.height}, {middle, 0}),
        2 * atom_count, "a second box adds to the selection");
    viewer.run("delete sele");
    CHECK_EQUAL(viewer.select_box({0, 0}, {2, 2}), 0,
                "an empty corner takes none");
    viewer.run("delete sele; disable right");
    CHECK_EQUAL(viewer.select_box({0, 0}, {settings.width, settings.height}),
                atom_count, "hidden atoms are not taken");
    viewer.run("enable; delete sele");

    CHECK_EQUAL(viewer.grid_cells_json(), std::string("[]"),
                "the overlay layout has no cells");
    viewer.run("set layout, grid");
    const std::string cells = viewer.grid_cells_json();
    CHECK(contains(cells, "\"name\": \"left\", \"left\": 0, \"top\": 0") &&
              contains(cells, "\"name\": \"right\", \"left\": " +
                                  std::to_string(middle)),
          "the grid gives each object a cell: " + cells);
    const Image& grid = viewer.render();
    CHECK_EQUAL(grid.width, settings.width, "the grid fills the image");
    const auto count_in_half = [&](Color color, bool is_right) {
        int count = 0;
        for (int row = 0; row < grid.height; ++row) {
            for (int column = is_right ? middle : 0;
                 column < (is_right ? grid.width : middle); ++column) {
                const std::size_t at =
                    (static_cast<std::size_t>(row) * grid.width + column) * 4;
                count += grid.rgba[at] == color.red &&
                         grid.rgba[at + 1] == color.green &&
                         grid.rgba[at + 2] == color.blue;
            }
        }
        return count;
    };
    CHECK(count_in_half(red, false) > 0 && count_in_half(red, true) == 0,
          "the first object is drawn in the first cell only");
    CHECK(count_in_half(blue, true) > 0 && count_in_half(blue, false) == 0,
          "the second in the second");
    const Pixel on_right = first_pixel(grid, blue);
    CHECK(contains(viewer.pick_json(on_right.column, on_right.row),
                   "\"object\": \"right\""),
          "a pixel of a cell picks that cell's object");
    CHECK_EQUAL(
        viewer.select_box({middle, 0}, {settings.width, settings.height}),
        atom_count, "a box over a cell takes what is drawn in it");
    CHECK_EQUAL(viewer.count_atoms("sele and left"), 0, "and nothing else");
    const int before_zoom = count_in_half(blue, true);
    viewer.zoom(0.5F);
    const Image& smaller = viewer.render();
    CHECK(count_pixels(smaller, blue) < before_zoom,
          "zooming out shrinks every cell's structure");
    viewer.run("set layout, overlay");
    CHECK_EQUAL(viewer.grid_cells_json(), std::string("[]"),
                "and the overlay returns");
}

void test_many_colors_and_transparency(const std::string& text) {
    Viewer viewer;
    viewer.set_settings_json(flat_settings_json());
    viewer.load_structure(text, "junction");
    viewer.run("as spheres");
    const std::size_t residue_count = parse_structure(text).residues.size();
    std::vector<std::string> colors(residue_count, "red");
    colors[0] = "";  // stays as it was
    viewer.color_residues("all", colors);
    const int red_pixels = count_pixels(viewer.render(), red);
    CHECK(red_pixels > 500, "every residue but the first turned red");
    colors[1] = "no-such-color";
    CHECK(
        testing::rejects([&] { viewer.color_residues("all", colors); }) &&
            testing::rejects([&] { viewer.color_residues("resi 1", colors); }),
        "a bad color or a wrong count changes nothing");
    CHECK_EQUAL(count_pixels(viewer.render(), red), red_pixels, "nothing");
    CHECK(viewer.undo() && count_pixels(viewer.render(), red) == 0,
          "all of it is one undo step");
    (void)viewer.redo();

    viewer.run("set transparency, 0.5, all");
    CHECK_EQUAL(count_pixels(viewer.render(), red), 0,
                "see-through red over white is no longer pure red");
    CHECK(testing::rejects([&] { viewer.run("set transparency, 2"); }),
          "transparency is 0 to 1");
    viewer.run("set transparency, 0");
    CHECK_EQUAL(count_pixels(viewer.render(), red), red_pixels, "solid again");
}

void test_pointer(const std::string& text) {
    constexpr Color selection_ring = {255, 0, 255, 255};
    constexpr Color hover_ring = {0, 170, 255, 255};
    Viewer viewer;
    viewer.set_settings_json(flat_settings_json());
    viewer.load_structure(text, "left");
    (void)viewer.add_structure(text, "right");
    viewer.run("set projection, orthographic; translate [40, 0, 0], right");
    viewer.run("as spheres; color red, left; color blue, right; zoom");
    const int atom_count = viewer.count_atoms("left");
    const Pixel on_left = first_pixel(viewer.render(), red);
    const Pixel on_right = first_pixel(viewer.render(), blue);

    CHECK(viewer.hover(on_left.column, on_left.row),
          "the pointer reaching an atom is a change");
    CHECK(!viewer.hover(on_left.column, on_left.row),
          "staying on the same residue is not");
    CHECK(count_pixels(viewer.render(), hover_ring) > 0,
          "a ring is drawn around what the pointer is on");
    CHECK(viewer.hover(0, 0) && !viewer.hover(0, 0) && !viewer.hover(-5, 900),
          "leaving it is a change, once");
    CHECK_EQUAL(count_pixels(viewer.render(), hover_ring), 0,
                "and removes the ring");
    viewer.hover_atoms("right");
    const int ring_around_object = count_pixels(viewer.render(), hover_ring);
    CHECK(ring_around_object > 0, "a selection can be marked as hovered");
    viewer.clear_hover();

    const std::string info = viewer.pick_json(on_left.column, on_left.row);
    CHECK(contains(info, "\"kind\": \"atom\"") &&
              contains(info, "\"object\": \"left\"") &&
              contains(info, "\"label\": \"left//"),
          "pick_json describes the atom: " + info);
    CHECK_EQUAL(viewer.pick_json(0, 0), "{\"kind\": \"none\"}",
                "and the background");

    viewer.run("set pick_level, object");
    CHECK(contains(viewer.click(on_right.column, on_right.row), "right//"),
          "a click names the atom under it");
    CHECK_EQUAL(viewer.count_atoms("sele"), atom_count,
                "pick level object: a click takes the whole object");
    CHECK_EQUAL(viewer.count_atoms("sele and left"), 0, "and only that one");
    CHECK(count_pixels(viewer.render(), selection_ring) > 0,
          "the selection gets its ring");
    CHECK(viewer.hover(on_right.column, on_right.row) &&
              count_pixels(viewer.render(), hover_ring) == ring_around_object,
          "the hover ring shows over the selection's");
    viewer.run("set pick_level, atom");
    (void)viewer.click(0, 0);
    (void)viewer.click(on_left.column, on_left.row);
    CHECK_EQUAL(viewer.count_atoms("sele"), 1, "pick level atom");
    viewer.run("set pick_level, chain");
    (void)viewer.click(on_left.column, on_left.row);
    CHECK_EQUAL(viewer.count_atoms("sele"), atom_count, "pick level chain");
    viewer.clear_hover();

    // Extra shapes: a tagged green ball in front of everything.
    viewer.run("disable; reset");
    viewer.set_shapes("markers",
                      R"({"spheres": [{"center": [0, 0, 0], "radius": 3,
                                       "color": "#00ff00", "tag": 7}]})");
    viewer.reset_view();
    const Image& with_marker = viewer.render();
    CHECK(is_color(with_marker, 50, 50, {0, 255, 0, 255}),
          "a shape is drawn, and the view fits it");
    const ImagePoint origin = viewer.project({0, 0, 0});
    CHECK(origin.column == 50.0F && origin.row == 50.0F,
          "project gives where a point is drawn");
    CHECK_EQUAL(viewer.pick_json(50, 50),
                "{\"kind\": \"shape\", \"group\": \"markers\", "
                "\"tag\": 7}",
                "a tagged shape reports its group and tag");
    CHECK_EQUAL(viewer.pick(50, 50), -1, "it is not an atom");
    CHECK(viewer.click(50, 50).empty() && viewer.count_atoms("sele") > 0,
          "a click on it leaves the selection alone");
    CHECK(testing::rejects(
              [&] { viewer.set_shapes("markers", "{\"balls\": 1}"); }),
          "bad shapes are rejected");
    viewer.set_shapes("markers", "{}");
    CHECK_EQUAL(count_pixels(viewer.render(), white), pixel_count,
                "an empty group removes its shapes");

    viewer.resize(64, 48);
    const Image& resized = viewer.render();
    CHECK(resized.width == 64 && resized.height == 48, "resize");
    CHECK(testing::rejects([&] { viewer.resize(0, 48); }), "a zero size");
}

}  // namespace

void run_tests(const std::string& fixture_dir) {
    const std::string text =
        testing::read_fixture(fixture_dir + "/two-way-junction.pdb");
    test_display_edits(parse_structure(text));
    Viewer viewer;
    viewer.load_structure(text);
    test_commands(viewer);
    test_remove_and_frames(viewer, text);
    test_objects(text);
    test_pointer(text);
    test_many_colors_and_transparency(text);
    test_undo(text);
    test_box_selection_and_grid(text);
    Viewer empty;
    CHECK_EQUAL(empty.render().width, Settings{}.width,
                "a viewer with nothing loaded renders");
}
