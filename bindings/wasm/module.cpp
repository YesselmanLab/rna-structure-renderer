/**
 * @file module.cpp
 * @brief embind module: the Viewer for JavaScript. js/index.js wraps it.
 *
 * Text arguments are bound through small lambdas because embind passes
 * std::string, not the std::string_view the Viewer takes.
 */

#include <emscripten/bind.h>
#include <emscripten/val.h>

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>
#include <vector>

#include "rna_render/viewer.hpp"

using emscripten::optional_override;
using emscripten::val;
using rna_render::Viewer;
using Text = const std::string&;

namespace {

/**
 * Renders and returns the pixels as a Uint8Array over the module's memory.
 *
 * No copy is made, so the array is only valid until the next render or
 * until memory grows; js/index.js draws it to the canvas at once.
 */
auto render(Viewer& viewer, bool is_fast) -> val {
    const rna_render::Image& image =
        viewer.render(is_fast ? rna_render::RenderQuality::fast
                              : rna_render::RenderQuality::full);
    return val(
        emscripten::typed_memory_view(image.rgba.size(), image.rgba.data()));
}

void set_residue_values(Viewer& viewer, const val& values) {
    viewer.set_residue_values(
        emscripten::convertJSArrayToNumberVector<float>(values));
}

/**
 * Copies a JavaScript array of numbers into a fixed-size one.
 *
 * @throws std::invalid_argument if it does not hold exactly Count numbers.
 */
template <std::size_t Count>
auto numbers_from(const val& values) -> std::array<float, Count> {
    const std::vector<float> given =
        emscripten::convertJSArrayToNumberVector<float>(values);
    if (given.size() != Count) {
        throw std::invalid_argument("expected " + std::to_string(Count) +
                                    " numbers, got " +
                                    std::to_string(given.size()));
    }
    std::array<float, Count> numbers{};
    std::copy_n(given.begin(), Count, numbers.begin());
    return numbers;
}

auto view(Viewer& viewer) -> val {
    const std::array<float, 13> values = viewer.view();
    return val::array(values.begin(), values.end());
}

auto object_placement(Viewer& viewer, Text name) -> val {
    const rna_render::PlacementNumbers values = viewer.object_placement(name);
    return val::array(values.begin(), values.end());
}

/** Returns [x, y, z] of the scene point drawn at an image point. */
auto unproject(Viewer& viewer, float column, float row, float depth) -> val {
    const rna_render::Vec3 point = viewer.unproject({column, row, depth});
    const std::array<float, 3> values = {point.x, point.y, point.z};
    return val::array(values.begin(), values.end());
}

/** Returns [column, row, depth] of a scene point on the image. */
auto project(Viewer& viewer, float x, float y, float z) -> val {
    const rna_render::ImagePoint point = viewer.project({x, y, z});
    const std::array<float, 3> values = {point.column, point.row, point.depth};
    return val::array(values.begin(), values.end());
}

auto default_settings_json() -> std::string {
    return rna_render::settings_to_json(rna_render::Settings{});
}

}  // namespace

EMSCRIPTEN_BINDINGS(rna_structure_renderer) {
    emscripten::function("defaultSettingsJson", &default_settings_json);
    emscripten::class_<Viewer>("Viewer")
        .constructor<>()
        // Structures and frames
        .function("loadStructure",
                  optional_override([](Viewer& viewer, Text text, Text name) {
                      viewer.load_structure(text, name);
                  }))
        .function("addStructure",
                  optional_override([](Viewer& viewer, Text text, Text name) {
                      return viewer.add_structure(text, name);
                  }))
        .function("addFrames",
                  optional_override([](Viewer& viewer, Text text, Text object) {
                      viewer.add_frames(text, object);
                  }))
        .function("frameCount", &Viewer::frame_count)
        .function("frame", &Viewer::frame)
        .function("setFrame", &Viewer::set_frame)
        .function("summaryJson", &Viewer::summary_json)
        // Moving objects
        .function("objectPlacement", &object_placement)
        .function("setObjectPlacement",
                  optional_override(
                      [](Viewer& viewer, Text name, const val& placement) {
                          viewer.set_object_placement(
                              name, numbers_from<12>(placement));
                      }))
        .function("moveObject", optional_override([](Viewer& viewer, Text name,
                                                     float right, float down) {
                      viewer.move_object(name, right, down);
                  }))
        .function("turnObject", optional_override([](Viewer& viewer, Text name,
                                                     float x, float y) {
                      viewer.turn_object(name, {x, y, 0.0F});
                  }))
        // Settings
        .function("setSettingsJson",
                  optional_override([](Viewer& viewer, Text json) {
                      viewer.set_settings_json(json);
                  }))
        .function("settingsJson", &Viewer::settings_json)
        .function("resize", &Viewer::resize)
        .function("releaseBuffers", &Viewer::release_buffers)
        .function("setResidueValues", &set_residue_values)
        // Selecting and editing
        .function("run", optional_override([](Viewer& viewer, Text commands) {
                      return viewer.run(commands);
                  }))
        .function("select",
                  optional_override([](Viewer& viewer, Text name, Text atoms) {
                      return viewer.select(name, atoms);
                  }))
        .function("deselect", &Viewer::deselect)
        .function("countAtoms",
                  optional_override([](Viewer& viewer, Text atoms) {
                      return viewer.count_atoms(atoms);
                  }))
        .function("disable", optional_override([](Viewer& viewer, Text atoms) {
                      viewer.disable(atoms);
                  }))
        .function("enable", optional_override([](Viewer& viewer, Text atoms) {
                      viewer.enable(atoms);
                  }))
        .function("color",
                  optional_override([](Viewer& viewer, Text color, Text atoms) {
                      viewer.color(color, atoms);
                  }))
        .function(
            "colorResidues", optional_override([](Viewer& viewer, Text atoms,
                                                  const val& colors) {
                viewer.color_residues(
                    atoms, emscripten::vecFromJSArray<std::string>(colors));
            }))
        .function("remove", optional_override([](Viewer& viewer, Text atoms) {
                      return viewer.remove(atoms);
                  }))
        .function("deleteNamed",
                  optional_override([](Viewer& viewer, Text name) {
                      viewer.delete_named(name);
                  }))
        .function("zoomTo", optional_override([](Viewer& viewer, Text atoms) {
                      viewer.zoom_to(atoms);
                  }))
        .function("setShapes",
                  optional_override([](Viewer& viewer, Text group, Text json) {
                      viewer.set_shapes(group, json);
                  }))
        // Pointer
        .function("atomLabel", &Viewer::atom_label)
        .function("pick", &Viewer::pick)
        .function("pickJson", &Viewer::pick_json)
        .function("click", &Viewer::click)
        .function("hover", &Viewer::hover)
        .function(
            "selectBox",
            +[](Viewer& viewer, int left, int top, int right, int bottom) {
                return viewer.select_box({left, top}, {right, bottom});
            })
        .function("gridCellsJson", &Viewer::grid_cells_json)
        .function("saveUndoPoint", &Viewer::save_undo_point)
        .function("undo", &Viewer::undo)
        .function("redo", &Viewer::redo)
        .function("hoverAtoms",
                  optional_override([](Viewer& viewer, Text atoms) {
                      viewer.hover_atoms(atoms);
                  }))
        .function("clearHover", &Viewer::clear_hover)
        // View
        .function("rotate", &Viewer::rotate)
        .function("zoom", &Viewer::zoom)
        .function("pan", &Viewer::pan)
        .function("resetView", &Viewer::reset_view)
        .function("view", &view)
        .function("setView",
                  optional_override([](Viewer& viewer, const val& values) {
                      viewer.set_view(numbers_from<13>(values));
                  }))
        .function("project", &project)
        .function("unproject", &unproject)
        .function("render", &render);
}
