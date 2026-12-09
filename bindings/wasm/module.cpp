/**
 * @file module.cpp
 * @brief embind module: the Viewer for JavaScript. js/index.js wraps it.
 */

#include <emscripten/bind.h>
#include <emscripten/val.h>

#include <algorithm>
#include <array>
#include <string>
#include <vector>

#include "rna_render/viewer.hpp"

using emscripten::val;
using rna_render::Viewer;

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

auto view(Viewer& viewer) -> val {
    const std::array<float, 13> values = viewer.view();
    return val::array(values.begin(), values.end());
}

void set_view(Viewer& viewer, const val& values) {
    const std::vector<float> numbers =
        emscripten::convertJSArrayToNumberVector<float>(values);
    std::array<float, 13> view{};
    std::copy_n(numbers.begin(), std::min(numbers.size(), view.size()),
                view.begin());
    viewer.set_view(view);
}

auto default_settings_json() -> std::string {
    return rna_render::settings_to_json(rna_render::Settings{});
}

}  // namespace

EMSCRIPTEN_BINDINGS(rna_structure_renderer) {
    emscripten::function("defaultSettingsJson", &default_settings_json);
    emscripten::class_<Viewer>("Viewer")
        .constructor<>()
        .function("loadStructure",
                  emscripten::optional_override(
                      [](Viewer& viewer, const std::string& text) {
                          viewer.load_structure(text);
                      }))
        .function("setSettingsJson",
                  emscripten::optional_override(
                      [](Viewer& viewer, const std::string& json) {
                          viewer.set_settings_json(json);
                      }))
        .function("settingsJson", &Viewer::settings_json)
        .function("setResidueValues", &set_residue_values)
        .function("run", emscripten::optional_override(
                             [](Viewer& viewer, const std::string& commands) {
                                 return viewer.run(commands);
                             }))
        .function("countAtoms",
                  emscripten::optional_override(
                      [](Viewer& viewer, const std::string& expression) {
                          return viewer.count_atoms(expression);
                      }))
        .function("atomLabel", &Viewer::atom_label)
        .function("pick", &Viewer::pick)
        .function("click", &Viewer::click)
        .function("addFrames", emscripten::optional_override(
                                   [](Viewer& viewer, const std::string& text) {
                                       viewer.add_frames(text);
                                   }))
        .function("frameCount", &Viewer::frame_count)
        .function("frame", &Viewer::frame)
        .function("setFrame", &Viewer::set_frame)
        .function("rotate", &Viewer::rotate)
        .function("zoom", &Viewer::zoom)
        .function("pan", &Viewer::pan)
        .function("resetView", &Viewer::reset_view)
        .function("view", &view)
        .function("setView", &set_view)
        .function("render", &render);
}
