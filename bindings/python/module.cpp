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
             [](Viewer& viewer, const std::string& text) {
                 viewer.load_structure(text);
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
        .def("add_frames",
             [](Viewer& viewer, const std::string& text) {
                 viewer.add_frames(text);
             })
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
