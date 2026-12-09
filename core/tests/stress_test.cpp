/**
 * @file stress_test.cpp
 * @brief Random sequences of viewer calls and damaged input.
 *
 * Nothing here checks a picture. The checks are that no call crashes or
 * throws anything but std::invalid_argument, and that the viewer stays
 * consistent whatever was asked of it. Run it under the address and
 * undefined-behavior sanitizers to catch what a plain run hides. The
 * environment variable RNA_RENDER_STRESS_STEPS sets the calls per seed.
 */

#include <array>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <functional>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "check.hpp"
#include "rna_render/commands.hpp"
#include "rna_render/scene.hpp"
#include "rna_render/selection.hpp"
#include "rna_render/settings.hpp"
#include "rna_render/structure.hpp"
#include "rna_render/viewer.hpp"

namespace {

using namespace rna_render;

/** Random choices from one seeded generator. */
class Dice {
public:
    explicit Dice(unsigned seed) : generator_(seed) {}

    /** Returns a whole number in [low, high]. */
    auto between(int low, int high) -> int {
        return std::uniform_int_distribution<int>(low, high)(generator_);
    }

    auto number(float low, float high) -> float {
        return std::uniform_real_distribution<float>(low, high)(generator_);
    }

    template <class Items>
    auto one_of(const Items& items) -> decltype(items[0]) {
        return items[static_cast<std::size_t>(
            between(0, static_cast<int>(items.size()) - 1))];
    }

private:
    std::mt19937 generator_;
};

const std::vector<std::string> selections = {
    "all", "none", "resi 1-5", "name P", "nucleic", "solvent", "junction",
    "hairpin", "sele", "pocket", "chain ''", "chain A", "byres name P around 5",
    "not backbone", "hydro", "index 1-50", "resi 100", "junction and resi 2+4",
    "organic", "base", "neighbor name P", "bychain resi 3", "/junction///1-3",
    "first", "all within 3 of name P", "resi 4-9 expand 4", "",
    // Malformed on purpose.
    "bogus_word", "resi 3-", "(", ")", "within 5 of", "resi", "name P and",
    "not", "chain A or or", "around 5", "resi 1-5 around -1", "index 0",
    "resi 99999999999999999999", "all around 1e30", "all around nan"};

const std::vector<std::string> representations = {
    "cartoon", "sticks", "spheres", "ball_and_stick", "everything", "ribbon"};

const std::vector<std::string> colors = {
    "red",           "#3050f8", "#12345678", "element",
    "nucleotide",    "chain",   "position",  "value",
    "no_such_color", "#12",     ""};

const std::vector<std::string> options = {
    "stick_radius, 0.4",      "sphere_scale, 0",    "sphere_scale, -1",
    "tube_radius, 2",         "tube_smoothness, 1", "tube_smoothness, 0",
    "tube_smoothness, 40",    "transparency, 0.5",  "transparency, 1",
    "transparency, 7",        "ribbon_width, 0",    "ribbon_width, 100",
    "base_style, ladder",     "base_style, none",   "nucleic_trace_atom, C4'",
    "nucleic_trace_atom, XX", "stick_radius, abc",  "ball_scale, 1e9"};

const std::vector<std::string> settings_commands = {
    "set layout, grid",
    "set layout, overlay",
    "set layout, rows",
    "set pick_level, atom",
    "set pick_level, residue",
    "set pick_level, chain",
    "set pick_level, object",
    "set supersample, 1",
    "set supersample, 3",
    "set supersample, 0",
    "set fog, 0",
    "set fog, 5",
    "set projection, orthographic",
    "set projection, perspective",
    "set field_of_view_degrees, 179",
    "set field_of_view_degrees, 0",
    "set outline.width_pixels, 0",
    "set outline.width_pixels, 6",
    "set ambient_occlusion.strength, 0",
    "set ambient_occlusion.radius, 0",
    "set ambient_occlusion.radius, 500",
    "set selection_highlight.halo_pixels, 0",
    "set hover_highlight.halo_pixels, 30",
    "set palette.value_max, 0",
    "set no_such_key, 1",
    "set outline, 3",
    "bg_color #00000000",
    "bg_color white",
    "set width, 0",
    "set height, 99999"};

const std::vector<std::string> object_names = {
    "junction", "hairpin", "extra", "extra_2", "nobody", "sele", ""};

/** One random PyMOL-style command, often with a damaged argument. */
auto random_command(Dice& dice) -> std::string {
    const std::string selection = dice.one_of(selections);
    const std::string object = dice.one_of(object_names);
    switch (dice.between(0, 21)) {
        case 0:
            return "select " + selection;
        case 1:
            return "select pocket, " + selection;
        case 2:
            return "deselect";
        case 3:
            return "delete " + dice.one_of(object_names);
        case 4:
            return "count_atoms " + selection;
        case 5:
            return "show " + dice.one_of(representations) + ", " + selection;
        case 6:
            return "hide " + dice.one_of(representations) + ", " + selection;
        case 7:
            return "as " + dice.one_of(representations) + ", " + selection;
        case 8:
            return "color " + dice.one_of(colors) + ", " + selection;
        case 9:
            return "set " + dice.one_of(options) + ", " + selection;
        case 10:
            return dice.one_of(settings_commands);
        case 11:
            return "remove " + selection;
        case 12:
            return "disable " + selection;
        case 13:
            return "enable " + selection;
        case 14:
            return "translate [" + std::to_string(dice.number(-30, 30)) +
                   ", 2, -3], " + object;
        case 15:
            return "rotate " + std::string(1, "xyzq"[dice.between(0, 3)]) +
                   ", " + std::to_string(dice.number(-400, 400)) + ", " +
                   object;
        case 16:
            return dice.between(0, 1) == 0 ? "undo" : "redo";
        case 17:
            return "zoom " + selection;
        case 18:
            return "orient " + selection + "; center " + selection;
        case 19:
            return "turn y, " + std::to_string(dice.number(-720, 720));
        case 20:
            return "frame " + std::to_string(dice.between(-1, 4));
        default:
            return dice.between(0, 1) == 0 ? "reset" : "nonsense 1, 2";
    }
}

/** Shapes JSON: valid most of the time, damaged otherwise. */
auto random_shapes(Dice& dice) -> std::string {
    static const std::vector<std::string> shapes = {
        "{}",
        R"({"spheres": [{"center": [0, 0, 0], "radius": 3, "color": "red", "tag": 7}]})",
        R"({"cylinders": [{"start": [0, 0, 0], "end": [0, 0, 0], "radius": 1}]})",
        R"({"cones": [{"base": [1, 1, 1], "tip": [1, 1, 1], "radius": 2, "tag": -5}]})",
        R"({"triangles": [{"a": [0, 0, 0], "b": [0, 0, 0], "c": [0, 0, 0]}]})",
        R"({"rings": [{"center": [0, 0, 0], "axis": [0, 1, 0], "radius": 9, "thickness": 0.3, "color": "#ff000080"}]})",
        R"({"rings": [{"center": [0, 0, 0], "axis": [1, 0, 0], "radius": 0, "thickness": 0, "degrees": 1, "from": [1, 0, 0]}]})",
        R"({"rings": [{"center": [0, 0, 0], "axis": [0, 0, 0], "radius": 1, "thickness": 1}]})",
        R"({"spheres": [{"center": [0, 0, 0], "radius": 6, "color": "#00ff0000"}]})",
        R"({"spheres": [{"center": [1e30, 0, 0], "radius": 1e30}]})",
        R"({"spheres": [{"center": [0, 0, 0], "radius": 0}]})",
        R"({"spheres": [{"center": [0, 0, 0], "radius": -2}]})",
        R"({"spheres": [{"center": [0, 0], "radius": 1}]})",
        R"({"spheres": [{"radius": 1}]})",
        R"({"spheres": {"center": [0, 0, 0]}})",
        R"({"cubes": []})",
        R"({"spheres": [{"center": [0, 0, 0], "radius": 1, "tag": 2147483647}]})",
        R"([1, 2, 3])",
        R"({"spheres": [)",
        ""};
    return dice.one_of(shapes);
}

/** State shared by the random calls of one run. */
struct Run {
    Viewer viewer;
    Dice dice;
    std::string junction;
    std::string hairpin;
    int width = 64;
    int height = 48;
    std::string last_call;  ///< what the latest random call was, for reports
};

auto random_pixel(Run& run) -> Pixel {
    return {run.dice.between(-10, run.width + 10),
            run.dice.between(-10, run.height + 10)};
}

/** Makes one random call on the viewer. */
void random_call(Run& run) {
    Viewer& viewer = run.viewer;
    Dice& dice = run.dice;
    const Pixel at = random_pixel(run);
    const std::string object = dice.one_of(object_names);
    const int kind = dice.between(0, 50);
    run.last_call = "call " + std::to_string(kind) + " on '" + object + "'";
    if (kind > 24) {
        const std::string command = random_command(dice);
        run.last_call = command;
    }
    // With a sanitizer the process stops at the fault: say what led to it.
    if (std::getenv("RNA_RENDER_STRESS_TRACE") != nullptr) {
        std::cerr << run.last_call << std::endl;
    }
    if (kind > 24) {
        (void)viewer.run(run.last_call);
        return;
    }
    switch (kind) {
        case 0:
            (void)viewer.add_structure(run.junction, "extra");
            break;
        case 1:
            (void)viewer.add_structure(run.hairpin, dice.one_of(object_names));
            break;
        case 2:
            viewer.load_structure(
                dice.between(0, 1) == 0 ? run.junction : run.hairpin,
                "junction");
            break;
        case 3:
            viewer.add_frames(
                dice.between(0, 1) == 0 ? run.hairpin : run.junction, object);
            break;
        case 4:
            viewer.set_frame(dice.between(-1, 5));
            break;
        case 5:
            (void)viewer.click(at.column, at.row);
            break;
        case 6:
            (void)viewer.hover(at.column, at.row);
            break;
        case 7:
            (void)viewer.select_box(at, random_pixel(run));
            break;
        case 8:
            (void)viewer.pick_json(at.column, at.row);
            break;
        case 9:
            run.width = dice.between(0, 90);
            run.height = dice.between(0, 70);
            viewer.resize(run.width, run.height);
            break;
        case 10:
            viewer.set_shapes(dice.one_of(object_names), random_shapes(dice));
            break;
        case 11:
            (void)viewer.project(
                {dice.number(-50, 50), 0.0F, dice.number(-1e6F, 1e6F)});
            break;
        case 12: {
            PlacementNumbers placement = viewer.object_placement(object);
            placement[static_cast<std::size_t>(dice.between(0, 11))] =
                dice.number(-3, 3);
            viewer.set_object_placement(object, placement);
            break;
        }
        case 13:
            viewer.move_object(object, dice.number(-40, 40),
                               dice.number(-40, 40));
            break;
        case 14:
            viewer.turn_object(object, {dice.number(-90, 90), 5.0F, 0.0F});
            break;
        case 15:
            viewer.rotate(dice.number(-200, 200), dice.number(-200, 200), 3.0F);
            break;
        case 16:
            viewer.zoom(dice.one_of(
                std::vector<float>{0.5F, 2.0F, 1e-6F, 1e6F, 0.0F, -1.0F}));
            break;
        case 17:
            viewer.pan(dice.number(-500, 500), dice.number(-500, 500));
            break;
        case 18:
            viewer.set_view(viewer.view());
            break;
        case 19: {
            const std::size_t count =
                dice.between(0, 3) == 0
                    ? static_cast<std::size_t>(dice.between(0, 40))
                    : viewer.structure().residues.size();
            std::vector<float> values(count, dice.number(-2, 2));
            if (!values.empty())
                values[0] = std::numeric_limits<float>::quiet_NaN();
            viewer.set_residue_values(std::move(values));
            break;
        }
        case 20:
            viewer.set_settings_json(viewer.settings_json());
            break;
        case 21:
            (void)viewer.atom_json(dice.between(-2, 1200));
            break;
        case 22:
            (void)viewer.atom_label(dice.between(-2, 1200));
            break;
        case 23:
            viewer.hover_atoms(dice.one_of(selections));
            break;
        case 24:
            viewer.clear_hover();
            viewer.save_undo_point();
            break;
        default:
            viewer.reset_view();
            break;
    }
}

/** Checks what must hold after any call, successful or rejected. */
void check_consistent(Run& run, const std::string& context) {
    Viewer& viewer = run.viewer;
    const std::size_t atom_count = viewer.structure().atoms.size();
    CHECK_EQUAL(static_cast<std::size_t>(viewer.count_atoms("all")), atom_count,
                "'all' is every atom, " + context);
    for (const auto& [name, mask] : viewer.named_selections()) {
        CHECK(mask.empty() || mask.size() == atom_count,
              "selection '" + name + "' fits the atoms, " + context);
    }
    const int frames = viewer.frame_count();
    CHECK(viewer.frame() >= 0 && viewer.frame() < std::max(frames, 1),
          "the frame shown exists, " + context);
    for (const Atom& atom : viewer.structure().atoms) {
        const Vec3 at = atom.position;
        if (!(std::isfinite(at.x) && std::isfinite(at.y) &&
              std::isfinite(at.z))) {
            CHECK(false, "atom positions stay finite, " + context);
            break;
        }
    }
    CHECK(!viewer.summary_json().empty() && !viewer.grid_cells_json().empty(),
          "the reports can be written, " + context);
    const Settings settings = settings_from_json(viewer.settings_json());
    const Image& image =
        viewer.render(run.dice.between(0, 3) == 0 ? RenderQuality::full
                                                  : RenderQuality::fast);
    CHECK(image.width == settings.width && image.height == settings.height &&
              image.rgba.size() == static_cast<std::size_t>(image.width) *
                                       static_cast<std::size_t>(image.height) *
                                       4,
          "the image has the size the settings give, " + context);
}

/** Runs @p step_count random calls from one seed. */
void stress_viewer(unsigned seed, int step_count,
                   const std::string& fixture_dir) {
    Run run{
        Viewer{},
        Dice(seed),
        testing::read_fixture(fixture_dir + "/two-way-junction.pdb"),
        testing::read_fixture(fixture_dir + "/small-hairpin-two-models.cif"),
        64,
        48,
        ""};
    run.viewer.set_settings_json(R"({"width": 64, "height": 48})");
    run.viewer.load_structure(run.junction, "junction");
    (void)run.viewer.add_structure(run.hairpin, "hairpin");
    (void)run.viewer.add_structure(
        testing::read_fixture(fixture_dir + "/ubiquitin-backbone.pdb"),
        "protein");
    for (int step = 0; step < step_count; ++step) {
        std::string context =
            "seed " + std::to_string(seed) + " step " + std::to_string(step);
        try {
            random_call(run);
            context += " after: " + run.last_call;
        } catch (const std::invalid_argument&) {
            // Bad input is rejected with a message: that is the contract.
        } catch (const std::exception& error) {
            CHECK(false, "only invalid_argument may be thrown, got '" +
                             std::string(error.what()) + "', " + context +
                             " in: " + run.last_call);
        }
        try {
            check_consistent(run, context);
        } catch (const std::exception& error) {
            CHECK(false, "a consistency check threw '" +
                             std::string(error.what()) + "', " + context);
        }
        if (testing::failure_count > 20) return;
    }
}

/** Returns @p text with a few random edits: bytes changed, cut or repeated. */
auto damaged(const std::string& text, Dice& dice) -> std::string {
    std::string out = text;
    const int edit_count = dice.between(1, 6);
    for (int i = 0; i < edit_count && !out.empty(); ++i) {
        const auto at = static_cast<std::size_t>(
            dice.between(0, static_cast<int>(out.size()) - 1));
        const auto length = static_cast<std::size_t>(dice.between(1, 60));
        switch (dice.between(0, 4)) {
            case 0:
                out[at] = static_cast<char>(dice.between(0, 255));
                break;
            case 1:
                out.erase(at, length);
                break;
            case 2:
                out.insert(at, out.substr(at, length));
                break;
            case 3:
                out.resize(at);
                break;
            default:
                out.insert(
                    at, std::string(length, "\n 9-.'\"_#"[dice.between(0, 8)]));
                break;
        }
    }
    return out;
}

/** Feeds damaged copies of @p text to @p reader, which may only reject them. */
void fuzz(const std::string& what, const std::string& text,
          const std::function<void(const std::string&)>& reader) {
    Dice dice(static_cast<unsigned>(text.size()) + 17U);
    for (int round = 0; round < 400; ++round) {
        const std::string input = damaged(text, dice);
        try {
            reader(input);
        } catch (const std::invalid_argument&) {
            // rejected, as it should be
        } catch (const std::exception& error) {
            CHECK(false, what + " threw '" + std::string(error.what()) +
                             "' on round " + std::to_string(round) +
                             "; the input is in stress-failure-input.txt");
            std::ofstream("stress-failure-input.txt", std::ios::binary)
                << input;
            return;
        }
    }
}

/** Parses, draws and exercises a structure a fuzzer produced. */
void use_structure(const std::string& text) {
    Viewer viewer;
    viewer.set_settings_json(R"({"width": 40, "height": 30})");
    viewer.load_structure(text, "fuzzed");
    (void)viewer.render();
    (void)viewer.summary_json();
    (void)viewer.run(
        "as sticks; show spheres, resi 1-3; orient; set layout, grid");
    (void)viewer.render(RenderQuality::fast);
    (void)viewer.select_box({0, 0}, {40, 30});
    (void)viewer.run("remove resi 2-4; frame 1; undo");
    (void)viewer.render();
}

/** Every input below once crashed, hung or drew garbage. */
void test_inputs_that_once_broke(const std::string& junction) {
    using testing::rejects;
    Viewer viewer;
    viewer.set_settings_json(R"({"width": 64, "height": 48})");
    viewer.load_structure(junction, "junction");
    const auto runs = [&](const std::string& commands) {
        return [&viewer, commands] { (void)viewer.run(commands); };
    };
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float infinity = std::numeric_limits<float>::infinity();

    CHECK(rejects(runs("set height, 99999")), "an image side has a limit");
    CHECK(rejects(runs("set supersample, 0")), "supersample is 1 to 4");
    CHECK(rejects(runs("set fog, nan")), "nan is not a number");
    CHECK(rejects(runs("set tube_smoothness, 40")), "sizes have a limit");
    CHECK(rejects([&] {
              viewer.set_settings_json(
                  R"({"width": 16384, "height": 16384, "supersample": 4})");
          }),
          "the whole image has a limit");
    CHECK(rejects(runs("select " + std::string(5000, '(') + "all" +
                       std::string(5000, ')'))),
          "nesting has a limit");
    std::string many_terms = "resi 1";
    for (int term = 2; term < 5000; ++term) {
        many_terms += " or resi " + std::to_string(term);
    }
    CHECK_EQUAL(viewer.count_atoms(many_terms), viewer.count_atoms("all"),
                "a long list of terms is no nesting");
    CHECK(rejects([&] {
              viewer.set_settings_json(std::string(5000, '[') +
                                       std::string(5000, ']'));
          }),
          "JSON nesting has a limit");
    CHECK(rejects([&] {
              viewer.set_shapes("far", R"({"spheres": [{"center": [0, 0, 0],
                                             "radius": 1e30}]})");
          }),
          "a shape has a largest size");
    CHECK(rejects([&] { (void)viewer.atom_label(1 << 30); }),
          "an atom index is checked");
    CHECK(rejects([&] { viewer.rotate(nan, 0.0F, 0.0F); }), "a turn of nan");
    CHECK(rejects([&] { viewer.pan(infinity, 0.0F); }), "a slide of infinity");
    std::array<float, 13> view = viewer.view();
    view[12] = 0.0F;
    CHECK(rejects([&] { viewer.set_view(view); }), "a view of no size");
    CHECK(rejects([&] { viewer.shift_object("junction", {nan, 0.0F, 0.0F}); }),
          "a move of nan");

    // Atoms far apart once asked the neighbor search for all of memory.
    (void)viewer.add_structure(junction, "far");
    viewer.shift_object("far", {900000.0F, 0.0F, 0.0F});
    CHECK(viewer.count_atoms("all within 3 of far") > 0, "far atoms are found");
    viewer.zoom(1e9F);
    viewer.zoom(1e-9F);
    (void)viewer.render();

    // More cells than pixels across: the last cells hang over the edge.
    for (int copy = 0; copy < 12; ++copy)
        (void)viewer.add_structure(junction, "");
    viewer.set_settings_json(R"({"width": 5, "height": 3, "layout": "grid"})");
    (void)viewer.render();
    viewer.release_buffers();
    CHECK_EQUAL(viewer.render().width, 5, "drawing goes on after a release");

    // A selection that asks for groups when no atom is left.
    (void)viewer.remove("all");
    CHECK_EQUAL(viewer.count_atoms("bychain resi 3"), 0, "no atoms, no groups");
    (void)viewer.render();

    CHECK(viewer.add_structure(junction, "mod\xC3\xA8le \x01") == "mod__le__",
          "an object name is plain ASCII");
}

}  // namespace

void run_tests(const std::string& fixture_dir) {
    test_inputs_that_once_broke(
        testing::read_fixture(fixture_dir + "/two-way-junction.pdb"));
    const char* wanted = std::getenv("RNA_RENDER_STRESS_STEPS");
    const int step_count = wanted != nullptr ? std::atoi(wanted) : 400;
    for (unsigned seed = 1; seed <= 6; ++seed) {
        stress_viewer(seed, step_count, fixture_dir);
    }

    const std::string junction =
        testing::read_fixture(fixture_dir + "/two-way-junction.pdb");
    const std::string hairpin =
        testing::read_fixture(fixture_dir + "/small-hairpin-two-models.cif");
    fuzz("a damaged PDB file", junction.substr(0, 4000), use_structure);
    fuzz("a damaged mmCIF file", hairpin.substr(0, 6000), use_structure);
    fuzz("a damaged protein file",
         testing::read_fixture(fixture_dir + "/ubiquitin-backbone.pdb")
             .substr(0, 8000),
         use_structure);
    fuzz("damaged settings", settings_to_json(Settings{}),
         [](const std::string& json) {
             (void)settings_to_json(settings_from_json(json));
         });
    fuzz(
        "damaged shapes",
        R"({"spheres": [{"center": [0, 1, 2], "radius": 1.5, "color": "#ff8800", "tag": 3}],
             "cylinders": [{"start": [0, 0, 0], "end": [8, 0, 0], "radius": 0.3}],
             "cones": [{"base": [8, 0, 0], "tip": [10, 0, 0], "radius": 0.7}],
             "triangles": [{"a": [0, 0, 0], "b": [1, 0, 0], "c": [0, 1, 0]}]})",
        [](const std::string& json) { (void)shapes_from_json(json); });
    const Structure structure = parse_structure(junction);
    fuzz("a damaged selection",
         "byres (name P+C4' and chain '' and resi 2-9+12) around 5.5 or not "
         "(nucleic within 3 of /junction//A/1-3/O*) and bychain neighbor elem "
         "MG",
         [&structure](const std::string& expression) {
             (void)Selection(expression).select(structure);
         });
}
