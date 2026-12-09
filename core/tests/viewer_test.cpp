/**
 * @file viewer_test.cpp
 * @brief Selections, display edits, commands, picking and frames through
 *        the Viewer.
 */

#include "rna_render/viewer.hpp"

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
          "zoom chain Q", "turn w, 5", "frame 9", "remove all", "fetch 1y26"}) {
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

}  // namespace

void run_tests(const std::string& fixture_dir) {
    const std::string text =
        testing::read_fixture(fixture_dir + "/two-way-junction.pdb");
    test_display_edits(parse_structure(text));
    Viewer viewer;
    viewer.load_structure(text);
    test_commands(viewer);
    test_remove_and_frames(viewer, text);
}
