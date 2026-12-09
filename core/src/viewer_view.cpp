/**
 * @file viewer_view.cpp
 * @brief Viewer: the camera, and moving objects across the screen.
 */

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <stdexcept>
#include <string>

#include "rna_render/viewer.hpp"

namespace rna_render {

namespace {

constexpr float radians_per_degree = 3.14159265F / 180.0F;
// Space left around the atoms zoom_to() frames, in angstroms.
constexpr float zoom_margin = 3.0F;

/**
 * Returns the positions of the selected atoms.
 *
 * @throws std::invalid_argument if none is selected: there is nothing to
 *         center on or zoom to.
 */
auto positions_of(const Structure& structure, const AtomMask& mask)
    -> std::vector<Vec3> {
    std::vector<Vec3> positions;
    for (std::size_t i = 0; i < mask.size(); ++i) {
        if (mask[i] != 0) positions.push_back(structure.atoms[i].position);
    }
    if (positions.empty()) {
        throw std::invalid_argument("the selection holds no atoms");
    }
    return positions;
}

/** Returns the mean of @p positions, which must not be empty. */
auto mean_of(const std::vector<Vec3>& positions) -> Vec3 {
    Vec3 sum;
    for (const Vec3 position : positions) sum = sum + position;
    return sum * (1.0F / static_cast<float>(positions.size()));
}

/** Returns the middle of the box around @p positions. */
auto box_center(const std::vector<Vec3>& positions) -> Vec3 {
    Vec3 low = positions.front();
    Vec3 high = low;
    for (const Vec3 p : positions) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y),
               std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y),
                std::max(high.z, p.z)};
    }
    return (low + high) * 0.5F;
}

/**
 * Returns the direction along which @p positions are most spread out.
 *
 * Power iteration on their covariance matrix; @p excluded, when not zero,
 * is a direction to stay perpendicular to (for the second-longest axis).
 */
auto longest_axis(const std::vector<Vec3>& positions, Vec3 excluded) -> Vec3 {
    const Vec3 mean = mean_of(positions);
    const auto without_excluded = [excluded](Vec3 v) {
        return v - excluded * dot(v, excluded);
    };
    // A start that is not perpendicular to anything in particular.
    Vec3 axis = normalized(without_excluded({0.61F, 0.53F, 0.59F}));
    constexpr int iterations = 50;  // converges far sooner for real shapes
    for (int i = 0; i < iterations; ++i) {
        Vec3 next;
        for (const Vec3 position : positions) {
            const Vec3 offset = position - mean;
            next = next + offset * dot(offset, axis);
        }
        next = without_excluded(next);
        if (length(next) == 0.0F) break;  // flat or one point: keep the guess
        axis = normalized(next);
    }
    return axis;
}

/** Returns the matrix whose rows are @p x, @p y and @p z. */
auto matrix_of_rows(Vec3 x, Vec3 y, Vec3 z) -> Mat3 {
    return {{x.x, x.y, x.z, y.x, y.y, y.z, z.x, z.y, z.z}};
}

/** Returns the turn by @p degrees about the x, then y, then z axis. */
auto turn_by(Vec3 degrees) -> Mat3 {
    return rotation_about({0, 0, 1}, degrees.z * radians_per_degree) *
           rotation_about({0, 1, 0}, degrees.y * radians_per_degree) *
           rotation_about({1, 0, 0}, degrees.x * radians_per_degree);
}

/**
 * Returns the true rotation nearest a product of rotations, so that the
 * rounding of thousands of small turns (a long drag) cannot add up to a
 * skew.
 */
auto as_rotation(const Mat3& product) -> Mat3 {
    const Vec3 x = normalized({product.m[0], product.m[1], product.m[2]});
    const Vec3 y_raw = {product.m[3], product.m[4], product.m[5]};
    const Vec3 y = normalized(y_raw - x * dot(y_raw, x));
    return matrix_of_rows(x, y, cross(x, y));
}

/**
 * Rejects numbers a view or a placement cannot hold: nan, infinity, and
 * anything past a million (angstroms, degrees or pixels).
 *
 * @throws std::invalid_argument naming @p what.
 */
void check_numbers(std::initializer_list<float> numbers, const char* what) {
    constexpr float largest = 1e6F;
    for (const float number : numbers) {
        if (std::abs(number) <= largest) continue;
        throw std::invalid_argument(std::string(what) +
                                    " must be finite numbers within 1e6");
    }
}

}  // namespace

/*===========================================================================
 *  Camera
 *==========================================================================*/

void Viewer::fit_view_if_unset() {
    if (is_view_unset_) rebuild_scene_if_stale();
}

auto Viewer::angstroms_per_pixel() const -> float {
    return 2.0F * camera_.view_radius /
           static_cast<float>(std::min(settings_.width, settings_.height));
}

void Viewer::rotate(float degrees_x, float degrees_y, float degrees_z) {
    check_numbers({degrees_x, degrees_y, degrees_z}, "the angles of a turn");
    fit_view_if_unset();
    camera_.rotation = as_rotation(turn_by({degrees_x, degrees_y, degrees_z}) *
                                   camera_.rotation);
}

void Viewer::zoom(float factor) {
    if (!(factor > 0.0F)) {
        throw std::invalid_argument("zoom factor must be > 0");
    }
    fit_view_if_unset();
    if (is_grid()) {
        grid_zoom_ = std::clamp(grid_zoom_ * factor, 1e-4F, 1e4F);
        return;
    }
    camera_.view_radius = std::clamp(camera_.view_radius / factor,
                                     min_view_radius, max_view_radius);
}

void Viewer::pan(float pixels_right, float pixels_down) {
    check_numbers({pixels_right, pixels_down}, "the pixels of a slide");
    fit_view_if_unset();
    const float scale = angstroms_per_pixel();
    const Vec3 shift_in_view = {-pixels_right * scale, pixels_down * scale,
                                0.0F};
    camera_.center =
        camera_.center + transposed(camera_.rotation) * shift_in_view;
}

void Viewer::reset_view() {
    grid_zoom_ = 1.0F;
    is_view_unset_ = true;
    rebuild_scene_if_stale();
}

void Viewer::center_on(std::string_view expression) {
    const std::vector<Vec3> positions =
        positions_of(structure_, mask_of(expression));
    fit_view_if_unset();
    camera_.center = box_center(positions);
}

void Viewer::zoom_to(std::string_view expression) {
    const std::vector<Vec3> positions =
        positions_of(structure_, mask_of(expression));
    fit_view_if_unset();
    camera_.center = box_center(positions);
    float reach = 0.0F;
    for (const Vec3 position : positions) {
        reach = std::max(reach, length(position - camera_.center));
    }
    camera_.view_radius = reach + zoom_margin;
}

void Viewer::orient(std::string_view expression) {
    const std::vector<Vec3> positions =
        positions_of(structure_, mask_of(expression));
    const Vec3 longest = longest_axis(positions, {});
    const Vec3 second = longest_axis(positions, longest);
    zoom_to(expression);
    // Rows are the scene directions that land on screen x, y and z.
    camera_.rotation = matrix_of_rows(longest, second, cross(longest, second));
}

auto Viewer::view() -> std::array<float, 13> {
    fit_view_if_unset();
    std::array<float, 13> values{};
    std::copy(camera_.rotation.m.begin(), camera_.rotation.m.end(),
              values.begin());
    values[9] = camera_.center.x;
    values[10] = camera_.center.y;
    values[11] = camera_.center.z;
    values[12] = camera_.view_radius;
    return values;
}

void Viewer::set_view(const std::array<float, 13>& values) {
    const bool is_finite =
        std::all_of(values.begin(), values.end(),
                    [](float value) { return std::isfinite(value); });
    if (!is_finite || values[12] < min_view_radius ||
        values[12] > max_view_radius) {
        throw std::invalid_argument(
            "a view is 13 finite numbers, the last between 0.01 and 1e6");
    }
    fit_view_if_unset();
    std::copy_n(values.begin(), 9, camera_.rotation.m.begin());
    camera_.center = {values[9], values[10], values[11]};
    camera_.view_radius = values[12];
}

auto Viewer::project(Vec3 point) -> ImagePoint {
    fit_view_if_unset();
    return rna_render::project(camera_, settings_, point);
}

auto Viewer::unproject(ImagePoint point) -> Vec3 {
    check_numbers({point.column, point.row, point.depth},
                  "the numbers of an image point");
    fit_view_if_unset();
    return rna_render::unproject(camera_, settings_, point);
}

/*===========================================================================
 *  Moving objects
 *==========================================================================*/

auto Viewer::object_placement(std::string_view name) const -> PlacementNumbers {
    const Placement& placement = object_named(name).placement;
    const std::array<float, 3> shift = {placement.translation.x,
                                        placement.translation.y,
                                        placement.translation.z};
    PlacementNumbers numbers{};
    for (int row = 0; row < 3; ++row) {
        std::copy_n(placement.rotation.m.begin() + row * 3, 3,
                    numbers.begin() + row * 4);
        numbers[row * 4 + 3] = shift[row];
    }
    return numbers;
}

void Viewer::set_object_placement(std::string_view name,
                                  const PlacementNumbers& placement) {
    Placement& target = object_named(name).placement;
    for (const float number : placement) {
        check_numbers({number}, "the 12 numbers of a placement");
    }
    for (int row = 0; row < 3; ++row) {
        std::copy_n(placement.begin() + row * 4, 3,
                    target.rotation.m.begin() + row * 3);
    }
    target.translation = {placement[3], placement[7], placement[11]};
    place_atoms();
}

void Viewer::shift_object(std::string_view name, Vec3 screen_offset) {
    check_numbers({screen_offset.x, screen_offset.y, screen_offset.z},
                  "the distances of a move");
    Placement& placement = object_named(name).placement;
    fit_view_if_unset();
    placement.translation =
        placement.translation + transposed(camera_.rotation) * screen_offset;
    place_atoms();
}

void Viewer::move_object(std::string_view name, float pixels_right,
                         float pixels_down) {
    check_numbers({pixels_right, pixels_down}, "the pixels of a move");
    fit_view_if_unset();
    const float scale = angstroms_per_pixel();
    shift_object(name, {pixels_right * scale, -pixels_down * scale, 0.0F});
}

void Viewer::turn_object(std::string_view name, Vec3 degrees) {
    check_numbers({degrees.x, degrees.y, degrees.z}, "the angles of a turn");
    Object& object = object_named(name);
    fit_view_if_unset();
    // The mean position turns with the atoms, so it stays where it is and
    // repeated turns do not make the object wander.
    Vec3 center;
    const int end = object.first_atom + object.atom_count;
    for (int atom = object.first_atom; atom < end; ++atom) {
        center = center + structure_.atoms[atom].position;
    }
    center = center * (1.0F / static_cast<float>(object.atom_count));
    // The turn is given in screen axes; this is the same turn in the scene.
    const Mat3 turn =
        transposed(camera_.rotation) * turn_by(degrees) * camera_.rotation;
    Placement& placement = object.placement;
    placement.rotation = as_rotation(turn * placement.rotation);
    placement.translation = turn * (placement.translation - center) + center;
    place_atoms();
}

}  // namespace rna_render
