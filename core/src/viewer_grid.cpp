/**
 * @file viewer_grid.cpp
 * @brief The grid layout of Viewer: every object drawn in its own cell.
 */

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "json.hpp"
#include "rna_render/viewer.hpp"

namespace rna_render {
namespace {

using json_detail::quoted;

/** Room left around a structure in its cell, as a factor of its radius. */
constexpr float cell_margin = 1.08F;

/** How many cells across and down, and the size of one in pixels. */
struct GridShape {
    int columns = 1;
    int rows = 1;
    int cell_width = 1;
    int cell_height = 1;
};

/** Lays @p cell_count cells out so that a cell's shorter side is longest. */
auto grid_shape(std::size_t cell_count, const Settings& settings) -> GridShape {
    const int count = std::max(1, static_cast<int>(cell_count));
    GridShape best;
    int best_side = 0;
    for (int columns = 1; columns <= count; ++columns) {
        const int rows = (count + columns - 1) / columns;
        const GridShape shape = {columns, rows,
                                 std::max(1, settings.width / columns),
                                 std::max(1, settings.height / rows)};
        const int side = std::min(shape.cell_width, shape.cell_height);
        // On a tie, side by side rather than stacked.
        if (side >= best_side) {
            best = shape;
            best_side = side;
        }
    }
    return best;
}

}  // namespace

auto Viewer::is_grid() const -> bool {
    return settings_.layout == Layout::grid && !structure_.objects.empty();
}

void Viewer::split_scene_by_object() {
    cell_scenes_.assign(structure_.objects.size(), Scene{});
    std::vector<std::uint32_t> object_of(structure_.atoms.size(), 0);
    for (std::size_t i = 0; i < structure_.objects.size(); ++i) {
        const Object& object = structure_.objects[i];
        std::fill_n(object_of.begin() + object.first_atom, object.atom_count,
                    static_cast<std::uint32_t>(i));
    }
    // Shapes an application added belong to no object: the grid leaves
    // them out.
    const auto share_out = [&](const auto& shapes, auto member) {
        for (const auto& shape : shapes) {
            if (shape.atom < 0) continue;
            const std::size_t cell =
                object_of[static_cast<std::size_t>(shape.atom)];
            (cell_scenes_[cell].*member).push_back(shape);
        }
    };
    share_out(scene_.spheres, &Shapes::spheres);
    share_out(scene_.cylinders, &Shapes::cylinders);
    share_out(scene_.triangles, &Shapes::triangles);
    for (Scene& cell : cell_scenes_) fit_bounds(cell);
}

auto Viewer::cell_view(std::size_t index) const -> CellView {
    const GridShape shape = grid_shape(cell_scenes_.size(), settings_);
    const Scene& cell = cell_scenes_[index];
    CellView view;
    view.settings = settings_;
    view.settings.width = shape.cell_width;
    view.settings.height = shape.cell_height;
    const int column = static_cast<int>(index) % shape.columns;
    const int row = static_cast<int>(index) / shape.columns;
    view.corner = {column * shape.cell_width, row * shape.cell_height};
    view.camera = {camera_.rotation, cell.center,
                   cell.radius * cell_margin / grid_zoom_};
    return view;
}

auto Viewer::cell_at(Pixel pixel) const -> int {
    const GridShape shape = grid_shape(cell_scenes_.size(), settings_);
    if (pixel.column < 0 || pixel.row < 0) return -1;
    const int column = pixel.column / shape.cell_width;
    const int row = pixel.row / shape.cell_height;
    const int index = row * shape.columns + column;
    const bool is_cell =
        column < shape.columns && index < static_cast<int>(cell_scenes_.size());
    return is_cell ? index : -1;
}

auto Viewer::render_grid(RenderQuality quality) -> const Image& {
    grid_image_.width = settings_.width;
    grid_image_.height = settings_.height;
    const Color back = settings_.background;
    const std::size_t pixel_count = static_cast<std::size_t>(settings_.width) *
                                    static_cast<std::size_t>(settings_.height);
    grid_image_.rgba.resize(pixel_count * 4);
    for (std::size_t i = 0; i < pixel_count; ++i) {
        const std::array<std::uint8_t, 4> bytes = {back.red, back.green,
                                                   back.blue, back.alpha};
        std::copy(
            bytes.begin(), bytes.end(),
            grid_image_.rgba.begin() + static_cast<std::ptrdiff_t>(i * 4));
    }
    for (std::size_t i = 0; i < cell_scenes_.size(); ++i) {
        CellView view = cell_view(i);
        if (quality == RenderQuality::fast) view.settings.supersample = 1;
        Scene& cell = cell_scenes_[i];
        // The marks are per atom of the whole structure: lend them.
        std::swap(cell.atom_marks, scene_.atom_marks);
        const Image& drawn =
            cell_renderer_.render(cell, view.camera, view.settings);
        std::swap(cell.atom_marks, scene_.atom_marks);
        paste_cell(drawn, view.corner);
    }
    return grid_image_;
}

void Viewer::paste_cell(const Image& cell, Pixel corner) {
    // With more cells than pixels across or down, the last cells hang over
    // the edge of the image: only the part inside is copied.
    const int columns = std::min(cell.width, grid_image_.width - corner.column);
    const int rows = std::min(cell.height, grid_image_.height - corner.row);
    if (columns <= 0) return;
    for (int row = 0; row < rows; ++row) {
        const std::size_t from = static_cast<std::size_t>(row) *
                                 static_cast<std::size_t>(cell.width) * 4;
        const std::size_t to =
            (static_cast<std::size_t>(corner.row + row) *
                 static_cast<std::size_t>(grid_image_.width) +
             static_cast<std::size_t>(corner.column)) *
            4;
        std::copy_n(cell.rgba.begin() + static_cast<std::ptrdiff_t>(from),
                    static_cast<std::size_t>(columns) * 4,
                    grid_image_.rgba.begin() + static_cast<std::ptrdiff_t>(to));
    }
}

auto Viewer::atom_image_points() -> std::vector<ImagePoint> {
    rebuild_scene_if_stale();
    std::vector<ImagePoint> points(structure_.atoms.size());
    if (!is_grid()) {
        for (std::size_t i = 0; i < points.size(); ++i) {
            points[i] = rna_render::project(camera_, settings_,
                                            structure_.atoms[i].position);
        }
        return points;
    }
    for (std::size_t i = 0; i < structure_.objects.size(); ++i) {
        const Object& object = structure_.objects[i];
        const CellView view = cell_view(i);
        const auto width = static_cast<float>(view.settings.width);
        const auto height = static_cast<float>(view.settings.height);
        const auto first = static_cast<std::size_t>(object.first_atom);
        const auto end = first + static_cast<std::size_t>(object.atom_count);
        for (std::size_t atom = first; atom < end; ++atom) {
            ImagePoint at = rna_render::project(
                view.camera, view.settings, structure_.atoms[atom].position);
            const bool is_in_cell = at.column >= 0.0F && at.column < width &&
                                    at.row >= 0.0F && at.row < height;
            // Outside its cell an atom is not drawn: put it off the image.
            constexpr float off_image = -1e9F;
            at.column = is_in_cell
                            ? at.column + static_cast<float>(view.corner.column)
                            : off_image;
            at.row += static_cast<float>(view.corner.row);
            points[atom] = at;
        }
    }
    return points;
}

auto Viewer::grid_cells_json() -> std::string {
    rebuild_scene_if_stale();
    if (!is_grid()) return "[]";
    std::string cells;
    for (std::size_t i = 0; i < cell_scenes_.size(); ++i) {
        const CellView view = cell_view(i);
        cells += (cells.empty() ? "" : ", ");
        cells += "{\"name\": " + quoted(structure_.objects[i].name) +
                 ", \"left\": " + std::to_string(view.corner.column) +
                 ", \"top\": " + std::to_string(view.corner.row) +
                 ", \"width\": " + std::to_string(view.settings.width) +
                 ", \"height\": " + std::to_string(view.settings.height) + "}";
    }
    return "[" + cells + "]";
}

}  // namespace rna_render
