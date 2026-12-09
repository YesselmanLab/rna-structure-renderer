/**
 * @file renderer_test.cpp
 * @brief Scene building, rendering, PNG encoding and the Viewer.
 */

#include <cmath>

#include "check.hpp"
#include "rna_render/png.hpp"
#include "rna_render/viewer.hpp"

using namespace rna_render;

namespace {

/** Flat, unlit settings: a surface shows exactly its own color. */
auto flat_settings() -> Settings {
    Settings settings;
    settings.width = 100;
    settings.height = 100;
    settings.supersample = 1;
    settings.projection = Projection::orthographic;
    settings.fog = 0.0F;
    settings.lighting = {{0, 0, 1}, 1.0F, 0.0F, 0.0F, 1.0F};
    settings.outline.width_pixels = 0.0F;
    settings.ambient_occlusion.strength = 0.0F;
    return settings;
}

auto pixel(const Image& image, int column, int row) -> Color {
    const std::uint8_t* p =
        &image.rgba[(static_cast<std::size_t>(row) * image.width + column) * 4];
    return {p[0], p[1], p[2], p[3]};
}

auto same(Color a, Color b) -> bool {
    return a.red == b.red && a.green == b.green && a.blue == b.blue &&
           a.alpha == b.alpha;
}

constexpr Color red = {255, 0, 0, 255};
constexpr Color blue = {0, 0, 255, 255};
constexpr Color white = {255, 255, 255, 255};

/** A camera whose image spans 20 x 20 angstroms: 5 pixels per angstrom. */
auto camera_20_angstroms() -> Camera {
    Camera camera;
    camera.view_radius = 10.0F;
    return camera;
}

void test_sphere_coverage_and_depth() {
    Scene scene;
    scene.radius = 10.0F;
    scene.spheres.push_back({{0, 0, 0}, 4.0F, red});
    scene.spheres.push_back({{0, 0, 5}, 1.0F, blue});  // nearer, smaller
    Renderer renderer;
    const Image& image =
        renderer.render(scene, camera_20_angstroms(), flat_settings());
    CHECK(same(pixel(image, 50, 50), blue),
          "the nearer sphere hides the farther");
    CHECK(same(pixel(image, 60, 50), red),
          "the farther sphere shows around it");
    CHECK(same(pixel(image, 2, 2), white), "the corner is background");
    int covered = 0;
    for (int row = 0; row < 100; ++row) {
        for (int column = 0; column < 100; ++column) {
            covered += same(pixel(image, column, row), white) ? 0 : 1;
        }
    }
    // A 4 A sphere at 5 px/A is a disc of radius 20 px: pi * 20^2 = 1257.
    CHECK(std::abs(covered - 1257) < 15, "sphere covers the area of its disc");
}

void test_cylinder_and_triangle() {
    Scene scene;
    scene.radius = 10.0F;
    scene.cylinders.push_back({{-6, 5, 0}, {6, 5, 0}, 1.0F, red});
    scene.triangles.push_back({{-6, -8, 0}, {6, -8, 0}, {0, -2, 0}, blue});
    Renderer renderer;
    const Image& image =
        renderer.render(scene, camera_20_angstroms(), flat_settings());
    // y = +5 A is 25 px above the middle row; the cylinder is 10 px thick.
    CHECK(same(pixel(image, 50, 25), red), "cylinder axis");
    CHECK(same(pixel(image, 50, 21), red), "inside the cylinder's radius");
    CHECK(same(pixel(image, 50, 18), white), "outside the cylinder's radius");
    CHECK(same(pixel(image, 10, 25), white), "past the cylinder's end");
    CHECK(same(pixel(image, 50, 75), blue), "inside the triangle");
    CHECK(same(pixel(image, 25, 65), white),
          "outside the triangle's slanted edge");
}

void test_perspective_enlarges_near_shapes() {
    Scene scene;
    scene.radius = 10.0F;
    scene.spheres.push_back({{-5, 0, 8}, 1.0F, red});
    scene.spheres.push_back({{5, 0, -8}, 1.0F, blue});
    Settings settings = flat_settings();
    settings.projection = Projection::perspective;
    settings.field_of_view_degrees = 40.0F;
    Renderer renderer;
    const Image& image =
        renderer.render(scene, camera_20_angstroms(), settings);
    int near_pixels = 0;
    int far_pixels = 0;
    for (int row = 0; row < 100; ++row) {
        for (int column = 0; column < 100; ++column) {
            near_pixels += same(pixel(image, column, row), red) ? 1 : 0;
            far_pixels += same(pixel(image, column, row), blue) ? 1 : 0;
        }
    }
    CHECK(far_pixels > 0 && near_pixels > 2 * far_pixels,
          "nearer sphere is drawn larger");
}

void test_effects() {
    Scene scene;
    scene.radius = 10.0F;
    scene.spheres.push_back({{0, 0, 0}, 4.0F, red});
    Renderer renderer;

    Settings settings = flat_settings();
    settings.background = {0, 0, 0, 0};
    settings.supersample = 2;
    const Image transparent =
        renderer.render(scene, camera_20_angstroms(), settings);
    CHECK_EQUAL(int(pixel(transparent, 2, 2).alpha), 0,
                "transparent background");
    CHECK_EQUAL(int(pixel(transparent, 50, 50).alpha), 255, "opaque structure");
    CHECK(same(pixel(transparent, 50, 50), red),
          "supersampled color is unchanged");

    settings = flat_settings();
    settings.outline.width_pixels = 2.0F;
    const Image outlined =
        renderer.render(scene, camera_20_angstroms(), settings);
    const Color rim = pixel(outlined, 50 + 21, 50);  // 1 px outside the disc
    CHECK(same(rim, Color{0, 0, 0, 255}),
          "outline drawn just outside the edge");
    CHECK(same(pixel(outlined, 50, 50), red), "no outline in the middle");

    settings = flat_settings();
    settings.lighting = {{0, 0, 1}, 0.0F, 1.0F, 0.0F, 1.0F};
    const Image lit = renderer.render(scene, camera_20_angstroms(), settings);
    CHECK(pixel(lit, 50, 50).red > 250, "facing the light: full brightness");
    CHECK(pixel(lit, 68, 50).red < 130, "near the limb: dim");

    settings = flat_settings();
    settings.width = 0;
    CHECK(testing::rejects([&] {
              (void)renderer.render(scene, camera_20_angstroms(), settings);
          }),
          "a zero-width image is rejected");
}

/** Counts the pixels of exactly @p color. */
auto count_pixels(const Image& image, Color color) -> int {
    int count = 0;
    for (int row = 0; row < image.height; ++row) {
        for (int column = 0; column < image.width; ++column) {
            count += same(pixel(image, column, row), color) ? 1 : 0;
        }
    }
    return count;
}

void test_marks_draw_rings() {
    Scene scene;
    scene.radius = 10.0F;
    scene.spheres.push_back({{-4, 0, 0}, 2.0F, red, 0});
    scene.spheres.push_back({{4, 0, 0}, 2.0F, blue, 1});
    Settings settings = flat_settings();
    settings.selection_highlight = {{0, 255, 0, 255}, 0.0F, 2.0F};
    settings.hover_highlight = {{255, 255, 0, 255}, 0.5F, 3.0F};
    const Color green = {0, 255, 0, 255};
    const Color yellow = {255, 255, 0, 255};
    Renderer renderer;
    const Camera camera = camera_20_angstroms();

    const Image& plain = renderer.render(scene, camera, settings);
    CHECK_EQUAL(count_pixels(plain, green) + count_pixels(plain, yellow), 0,
                "no marks, no rings");

    scene.atom_marks = {mark_selected, 0};
    const Image& selected = renderer.render(scene, camera, settings);
    // Atom 0 spans columns 20-40 on row 50; its ring is 2 pixels wide.
    CHECK(same(pixel(selected, 18, 50), green) &&
              same(pixel(selected, 41, 50), green) &&
              same(pixel(selected, 30, 38), green),
          "a ring surrounds the selected atom");
    CHECK(same(pixel(selected, 16, 50), settings.background),
          "and reaches no farther than its width");
    CHECK(same(pixel(selected, 30, 50), red),
          "strength 0 leaves the atom's own color");
    CHECK(same(pixel(selected, 70, 50), blue) &&
              same(pixel(selected, 58, 50), settings.background),
          "the unmarked atom has none");

    scene.atom_marks = {mark_selected, mark_hovered};
    const Image& both = renderer.render(scene, camera, settings);
    CHECK(same(pixel(both, 57, 50), yellow), "the hover ring has its width");
    CHECK(same(pixel(both, 70, 50), mix(blue, yellow, 0.5F)),
          "strength tints the hovered atom");
    CHECK(same(pixel(both, 18, 50), green), "each mark keeps its own ring");

    // A ring covers a neighbor that is not marked, in front or behind.
    scene.spheres.push_back({{-7, 0, 5}, 1.0F, blue, 1});
    scene.atom_marks = {mark_selected, 0};
    const Image& covered = renderer.render(scene, camera, settings);
    CHECK(same(pixel(covered, 19, 50), green),
          "the ring is drawn over an unmarked neighbor");
}

void test_projection() {
    Camera camera = camera_20_angstroms();
    camera.center = {1, 2, 3};
    Settings settings = flat_settings();
    const ImagePoint center = project(camera, settings, {1, 2, 3});
    CHECK(center.column == 50.0F && center.row == 50.0F && center.depth == 0.0F,
          "the camera's center lands mid-image");
    const ImagePoint aside = project(camera, settings, {3, 3, 8});
    CHECK(aside.column == 60.0F && aside.row == 45.0F && aside.depth == 5.0F,
          "5 pixels per angstrom; rows run downward");
    settings.projection = Projection::perspective;
    CHECK(project(camera, settings, {3, 3, 8}).column > 60.0F,
          "perspective pushes near points outward");
    for (const Projection projection :
         {Projection::orthographic, Projection::perspective}) {
        settings.projection = projection;
        const Vec3 back =
            unproject(camera, settings, project(camera, settings, {3, 3, 8}));
        CHECK(length(back - Vec3{3, 3, 8}) < 1e-3F,
              "unproject is the reverse of project");
    }
}

void test_translucent_shapes() {
    Scene scene;
    scene.radius = 10.0F;
    scene.spheres.push_back({{0, 0, 0}, 4.0F, red});
    scene.spheres.push_back({{0, 0, 5}, 2.0F, {0, 0, 255, 128}});   // in front
    scene.spheres.push_back({{0, 0, -5}, 1.0F, {0, 255, 0, 128}});  // behind
    scene.spheres.push_back({{7, 7, 0}, 1.0F, {0, 0, 255, 128}});   // aside
    Renderer renderer;
    const Image& image =
        renderer.render(scene, camera_20_angstroms(), flat_settings());
    const auto is_near = [](Color color, Color wanted) {
        return std::abs(color.red - wanted.red) <= 2 &&
               std::abs(color.green - wanted.green) <= 2 &&
               std::abs(color.blue - wanted.blue) <= 2;
    };
    CHECK(is_near(pixel(image, 50, 50), {127, 0, 128, 255}),
          "half-clear blue over red is purple");
    CHECK(same(pixel(image, 65, 50), red),
          "beside it, and in front of a hidden translucent shape, plain red");
    CHECK(is_near(pixel(image, 85, 15), {127, 127, 255, 255}),
          "over the background it is pale");
    CHECK_EQUAL(
        renderer.pick(scene, camera_20_angstroms(), flat_settings(), {2, 2}),
        -1, "the background is still nothing");
}

void test_shapes_from_json() {
    const Shapes shapes = shapes_from_json(R"({
        "spheres": [{"center": [0, 0, 0], "radius": 2, "color": "red"}],
        "cylinders": [{"start": [0, 0, 0], "end": [5, 0, 0], "radius": 0.5,
                       "color": "#0000ff", "tag": 3}],
        "cones": [{"base": [5, 0, 0], "tip": [7, 0, 0], "radius": 1}],
        "triangles": [{"a": [0, 0, 0], "b": [1, 0, 0], "c": [0, 9, 0]}]})");
    CHECK_EQUAL(shapes.cylinders.size(), 1U, "one cylinder");
    CHECK_EQUAL(shapes.spheres.size(), 3U, "a cylinder's ends are rounded");
    CHECK(same(shapes.spheres[0].color, red) && shapes.spheres[0].atom == -1,
          "a sphere with a color name and no tag");
    CHECK(same(shapes.cylinders[0].color, blue) &&
              shapes.cylinders[0].atom == 3 && shapes.spheres[2].atom == 3,
          "a tag is carried by every part of a shape");
    CHECK_EQUAL(shapes.triangles.size(), 2U * 24U + 1U,
                "a cone is a fan of sides and a closing disc");

    Scene scene;
    add_shapes(scene, shapes);
    fit_bounds(scene);
    // Their points run from 0 to 7 in x, -1 to 9 in y and -1 to 1 in z; the
    // farthest surface from the middle is the sphere's, 2 beyond the origin.
    const Vec3 middle = {3.5F, 4.0F, 0.0F};
    CHECK(length(scene.center - middle) < 1e-3F,
          "bounds cover every kind of shape");
    CHECK(std::fabs(scene.radius - (length(middle) + 2.0F)) < 1e-3F,
          "and reach the farthest surface");

    for (const char* bad :
         {R"({"cubes": []})", R"({"spheres": [{"center": [0, 0, 0]}]})",
          R"({"spheres": [{"center": [0, 0], "radius": 1}]})",
          R"({"spheres": [{"center": [0, 0, 0], "radius": 1,
                                             "colour": "red"}]})",
          R"({"spheres": {}})", R"([1, 2])"}) {
        CHECK(testing::rejects([bad] { (void)shapes_from_json(bad); }),
              std::string("rejected: ") + bad);
    }
}

void test_rings_and_protein_ribbons(const std::string& fixture_dir) {
    const Shapes ring = shapes_from_json(
        R"({"rings": [{"center": [0, 0, 0], "axis": [0, 0, 2], "radius": 5,
                        "thickness": 0.2, "color": "red", "tag": 4}]})");
    CHECK_EQUAL(ring.cylinders.size(), std::size_t{60}, "a ring is 60 rods");
    bool is_round = true;
    for (const Cylinder& rod : ring.cylinders) {
        is_round = is_round && std::fabs(length(rod.start) - 5.0F) < 1e-3F &&
                   std::fabs(rod.start.z) < 1e-3F && rod.atom == 4;
    }
    CHECK(is_round, "all on the circle about the axis, all tagged");
    const Shapes arc = shapes_from_json(
        R"({"rings": [{"center": [0, 0, 0], "axis": [0, 0, 1], "radius": 5,
                        "thickness": 0.2, "degrees": 90, "from": [0, 3, 0]}]})");
    CHECK_EQUAL(arc.cylinders.size(), std::size_t{15}, "a quarter is 15");
    CHECK(length(arc.cylinders.front().start - Vec3{0, 5, 0}) < 1e-3F &&
              length(arc.cylinders.back().end - Vec3{-5, 0, 0}) < 1e-3F,
          "an arc starts at `from` and turns counter-clockwise");
    CHECK(testing::rejects([] {
              (void)shapes_from_json(
                  R"({"rings": [{"center": [0, 0, 0], "axis": [0, 0, 0],
                                  "radius": 5, "thickness": 1}]})");
          }),
          "a ring needs an axis");

    const Structure protein = parse_structure(
        testing::read_fixture(fixture_dir + "/ubiquitin-backbone.pdb"));
    Settings settings;
    const Scene ribbon = build_scene(protein, settings);
    const bool is_smooth = !ribbon.triangles.empty() &&
                           length(ribbon.triangles.front().normals[0]) > 0.9F;
    CHECK(is_smooth, "helices and strands are ribbons with smooth normals");
    // Ubiquitin: a 12-residue helix, a short one, and a five-strand sheet.
    const std::size_t pieces = ribbon.triangles.size() / 2;
    const auto per_residue =
        static_cast<std::size_t>(settings.styles.front().tube_smoothness);
    CHECK(pieces > 35 * per_residue && pieces < 60 * per_residue,
          "about 45 of its 76 residues are helix or strand, got " +
              std::to_string(pieces / per_residue));
    for (Style& style : settings.styles) style.ribbon_width = 0.0F;
    CHECK(build_scene(protein, settings).triangles.empty(),
          "ribbon_width 0 draws the plain tube");
}

void test_scene_building(const std::string& fixture_dir) {
    Structure structure = parse_structure(
        testing::read_fixture(fixture_dir + "/two-way-junction.pdb"));
    Settings settings;
    settings.styles.resize(1);
    settings.styles[0].select = "name P";
    settings.styles[0].representation = Representation::spheres;
    settings.styles[0].color_scheme = ColorScheme::value;
    structure.residue_values.assign(structure.residues.size(), std::nanf(""));
    structure.residue_values[1] = 1.0F;  // the top of the default range
    const Scene spheres = build_scene(structure, settings);
    // The two strands' first residues have no phosphate.
    CHECK_EQUAL(spheres.spheres.size(), 15U, "one sphere per phosphorus");
    CHECK(
        same(spheres.spheres[0].color, settings.palette.value_gradient.back()),
        "a residue's value picks its color");
    CHECK(same(spheres.spheres[1].color, settings.palette.value_missing),
          "NaN draws the missing-value color");
    CHECK_EQUAL(spheres.spheres[0].radius, 1.8F, "van der Waals radius of P");

    settings.styles[0].select = "all";
    settings.styles[0].representation = Representation::sticks;
    const Scene sticks = build_scene(structure, settings);
    CHECK_EQUAL(sticks.cylinders.size(), 2 * structure.bonds.size(),
                "two half-sticks per bond");

    const Scene cartoon = build_scene(structure, Settings{});
    // 17 bases: 10 purines (two rings, 11 triangles) and 7 pyrimidines (6).
    CHECK_EQUAL(cartoon.triangles.size(), 10U * 11U + 7U * 6U, "base slabs");
    // Two strands of 9 and 8 residues: 15 spans of 6 segments each.
    const std::size_t tube_segments = 15U * 6U;
    const std::size_t base_rods = 17U + 10U * 11U + 7U * 6U;
    CHECK_EQUAL(cartoon.cylinders.size(), tube_segments + base_rods,
                "tube breaks between strands");
    CHECK(cartoon.radius > 10.0F && cartoon.radius < 30.0F,
          "bounding radius in angstroms");

    settings.styles[0].select = "chain Z";
    CHECK(build_scene(structure, settings).spheres.empty(),
          "nothing selected: empty scene");
}

void test_viewer_and_png(const std::string& fixture_dir) {
    Viewer viewer;
    viewer.load_structure(
        testing::read_fixture(fixture_dir + "/two-way-junction.pdb"));
    viewer.set_settings_json(R"({"width": 160, "height": 120})");
    const Image first = viewer.render();
    CHECK_EQUAL(first.rgba.size(), 160U * 120U * 4U, "image size");
    viewer.rotate(0.0F, 90.0F, 0.0F);
    CHECK(viewer.render().rgba != first.rgba, "rotating changes the image");
    viewer.reset_view();
    CHECK(viewer.render().rgba == first.rgba,
          "reset_view restores the first image");
    viewer.zoom(2.0F);
    viewer.pan(30.0F, 0.0F);
    viewer.pan(-30.0F, 0.0F);
    viewer.zoom(0.5F);
    CHECK(viewer.render().rgba == first.rgba, "zoom and pan undo exactly");
    CHECK_EQUAL(viewer.render(RenderQuality::fast).width, 160,
                "fast frames keep the size");
    viewer.rotate(10.0F, 20.0F, 30.0F);
    viewer.zoom(1.5F);
    const std::array<float, 13> saved_view = viewer.view();
    const Image turned = viewer.render();
    viewer.reset_view();
    viewer.set_view(saved_view);
    CHECK(viewer.render().rgba == turned.rgba,
          "a saved view is restored exactly");
    viewer.reset_view();

    CHECK(testing::rejects([&] {
              viewer.set_settings_json(R"({"styles": [{"select": "bogus"}]})");
          }),
          "a bad selection is rejected when the settings are set");
    CHECK(viewer.render().rgba == first.rgba,
          "rejected settings leave the old ones in use");
    CHECK(testing::rejects([&] { viewer.set_residue_values({1.0F, 2.0F}); }),
          "residue values must match the residue count");

    const std::vector<std::uint8_t> png = encode_png(first);
    const std::vector<std::uint8_t> signature = {0x89, 'P',  'N',  'G',
                                                 '\r', '\n', 0x1A, '\n'};
    CHECK(std::vector<std::uint8_t>(png.begin(), png.begin() + 8) == signature,
          "PNG signature");
    // Signature 8, IHDR 25, IDAT 12 + zlib (2 + 5 per 64 kB block + data + 4),
    // IEND 12.
    const std::size_t raw = 120U * (160U * 4U + 1U);
    CHECK_EQUAL(png.size(), 8U + 25U + 12U + 2U + 5U * 2U + raw + 4U + 12U,
                "PNG size");
}

}  // namespace

void run_tests(const std::string& fixture_dir) {
    test_marks_draw_rings();
    test_projection();
    test_translucent_shapes();
    test_shapes_from_json();
    test_sphere_coverage_and_depth();
    test_cylinder_and_triangle();
    test_perspective_enlarges_near_shapes();
    test_effects();
    test_scene_building(fixture_dir);
    test_rings_and_protein_ribbons(fixture_dir);
    test_viewer_and_png(fixture_dir);
}
