/**
 * @file module.cpp
 * @brief pybind11 module `rna_structure_renderer._core`: the Viewer.
 *
 * Kept to plain types (str, list, bytes, numpy array); the Python package
 * adds the dict <-> JSON convenience on top.
 */

#include <pybind11/numpy.h>
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include "rna_render/png.hpp"
#include "rna_render/viewer.hpp"

namespace py = pybind11;
using rna_render::Viewer;
using Text = const std::string&;

namespace {

auto quality_from(bool is_fast) -> rna_render::RenderQuality {
    return is_fast ? rna_render::RenderQuality::fast
                   : rna_render::RenderQuality::full;
}

}  // namespace

PYBIND11_MODULE(_core, module) {
    module.doc() = "C++ core of rna_structure_renderer.";
    module.def("default_settings_json", [] {
        return rna_render::settings_to_json(rna_render::Settings{});
    });

    module.def(
        "encode_png",
        [](const py::array_t<std::uint8_t, py::array::c_style |
                                               py::array::forcecast>& pixels) {
            const bool is_rgba = pixels.ndim() == 3 && pixels.shape(2) == 4;
            if (!is_rgba) {
                throw std::invalid_argument(
                    "encode_png needs an array of shape (height, width, 4)");
            }
            rna_render::Image image;
            image.height = static_cast<int>(pixels.shape(0));
            image.width = static_cast<int>(pixels.shape(1));
            image.rgba.assign(pixels.data(), pixels.data() + pixels.size());
            const std::vector<std::uint8_t> png = rna_render::encode_png(image);
            return py::bytes(reinterpret_cast<const char*>(png.data()),
                             png.size());
        });

    py::class_<Viewer>(module, "Viewer")
        .def(py::init<>())
        .def("load_structure",
             [](Viewer& viewer, Text text, Text name) {
                 viewer.load_structure(text, name);
             })
        .def("add_structure",
             [](Viewer& viewer, Text text, Text name) {
                 return viewer.add_structure(text, name);
             })
        .def("summary_json", &Viewer::summary_json)
        .def("object_placement",
             [](const Viewer& viewer, Text name) {
                 return viewer.object_placement(name);
             })
        .def("set_object_placement",
             [](Viewer& viewer, Text name,
                const rna_render::PlacementNumbers& placement) {
                 viewer.set_object_placement(name, placement);
             })
        .def(
            "shift_object",
            [](Viewer& viewer, Text name, float right, float up, float toward) {
                viewer.shift_object(name, {right, up, toward});
            })
        .def("turn_object",
             [](Viewer& viewer, Text name, float x, float y, float z) {
                 viewer.turn_object(name, {x, y, z});
             })
        .def("resize", &Viewer::resize)
        .def("release_buffers", &Viewer::release_buffers)
        .def("disable",
             [](Viewer& viewer, Text atoms) { viewer.disable(atoms); })
        .def("enable", [](Viewer& viewer, Text atoms) { viewer.enable(atoms); })
        .def("color", [](Viewer& viewer, Text color,
                         Text atoms) { viewer.color(color, atoms); })
        .def("color_residues",
             [](Viewer& viewer, Text atoms,
                const std::vector<std::string>& colors) {
                 viewer.color_residues(atoms, colors);
             })
        .def("remove",
             [](Viewer& viewer, Text atoms) { return viewer.remove(atoms); })
        .def("delete_named",
             [](Viewer& viewer, Text name) { viewer.delete_named(name); })
        .def("set_shapes", [](Viewer& viewer, Text group,
                              Text json) { viewer.set_shapes(group, json); })
        .def("pick_json", &Viewer::pick_json)
        .def("atom_json", &Viewer::atom_json)
        .def("hover", &Viewer::hover)
        .def("select_box",
             [](Viewer& viewer, int left, int top, int right, int bottom) {
                 return viewer.select_box({left, top}, {right, bottom});
             })
        .def("grid_cells_json", &Viewer::grid_cells_json)
        .def("save_undo_point", &Viewer::save_undo_point)
        .def("undo", &Viewer::undo)
        .def("redo", &Viewer::redo)
        .def("hover_atoms",
             [](Viewer& viewer, Text atoms) { viewer.hover_atoms(atoms); })
        .def("clear_hover", &Viewer::clear_hover)
        .def("project",
             [](Viewer& viewer, float x, float y, float z) {
                 const rna_render::ImagePoint point = viewer.project({x, y, z});
                 return py::make_tuple(point.column, point.row, point.depth);
             })
        .def("unproject",
             [](Viewer& viewer, float column, float row, float depth) {
                 const rna_render::Vec3 point =
                     viewer.unproject({column, row, depth});
                 return py::make_tuple(point.x, point.y, point.z);
             })
        .def("set_settings_json",
             [](Viewer& viewer, const std::string& json) {
                 viewer.set_settings_json(json);
             })
        .def("settings_json", &Viewer::settings_json)
        .def("set_residue_values", &Viewer::set_residue_values)
        .def("run",
             [](Viewer& viewer, const std::string& commands) {
                 return viewer.run(commands);
             })
        .def("select",
             [](Viewer& viewer, const std::string& name,
                const std::string& expression) {
                 return viewer.select(name, expression);
             })
        .def("atoms",
             [](const Viewer& viewer, const std::string& expression) {
                 const rna_render::AtomMask mask =
                     rna_render::Selection(expression)
                         .select(viewer.structure(), viewer.named_selections());
                 std::vector<int> atoms;
                 for (std::size_t i = 0; i < mask.size(); ++i) {
                     if (mask[i] != 0) atoms.push_back(static_cast<int>(i));
                 }
                 return atoms;
             })
        .def("atom_label", &Viewer::atom_label)
        .def("pick", &Viewer::pick)
        .def("click", &Viewer::click)
        .def("add_frames", [](Viewer& viewer, Text text,
                              Text object) { viewer.add_frames(text, object); })
        .def("frame_count", &Viewer::frame_count)
        .def("frame", &Viewer::frame)
        .def("set_frame", &Viewer::set_frame)
        .def("rotate", &Viewer::rotate)
        .def("zoom", &Viewer::zoom)
        .def("pan", &Viewer::pan)
        .def("reset_view", &Viewer::reset_view)
        .def("view", &Viewer::view)
        .def("set_view", &Viewer::set_view)
        .def("residues",
             [](const Viewer& viewer) {
                 py::list residues;
                 const rna_render::Structure& structure = viewer.structure();
                 for (const rna_render::Residue& residue : structure.residues) {
                     residues.append(py::make_tuple(
                         structure.chains[residue.chain_index].id,
                         residue.number, residue.name));
                 }
                 return residues;
             })
        .def("render",
             [](Viewer& viewer, bool is_fast) {
                 const rna_render::Image& image =
                     viewer.render(quality_from(is_fast));
                 // Copies: the viewer reuses its buffer on the next frame.
                 return py::array_t<std::uint8_t>(
                     {image.height, image.width, 4}, image.rgba.data());
             })
        .def("render_png", [](Viewer& viewer, bool is_fast) {
            const std::vector<std::uint8_t> png =
                rna_render::encode_png(viewer.render(quality_from(is_fast)));
            return py::bytes(reinterpret_cast<const char*>(png.data()),
                             png.size());
        });
}
