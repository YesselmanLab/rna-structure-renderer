/**
 * @file viewer.cpp
 * @brief Viewer: structure, display, selections and camera behind one
 *        interface.
 */

#include "rna_render/viewer.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

#include "rna_render/commands.hpp"

namespace rna_render {

namespace {

constexpr float radians_per_degree = 3.14159265F / 180.0F;
// The selection a mouse click edits, as in PyMOL.
constexpr const char* clicked_selection = "sele";
// Space left around the atoms zoom_to() frames, in angstroms.
constexpr float zoom_margin = 3.0F;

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
        if (length(next) == 0.0F)
            break;  // flat or single point: keep the guess
        axis = normalized(next);
    }
    return axis;
}

/** Keeps the entries of a per-atom vector whose atom was not removed. */
template <class Entry>
void drop_removed(std::vector<Entry>& per_atom, const AtomMask& is_removed) {
    if (per_atom.empty()) return;
    std::size_t kept = 0;
    for (std::size_t i = 0; i < is_removed.size(); ++i) {
        if (is_removed[i] == 0) per_atom[kept++] = per_atom[i];
    }
    per_atom.resize(kept);
}

/** Maps the names `color` accepts besides plain colors to their schemes. */
auto scheme_named(std::string_view name) -> std::optional<ColorScheme> {
    if (name == "element" || name == "atomic") return ColorScheme::element;
    if (name == "nucleotide") return ColorScheme::nucleotide;
    if (name == "chain") return ColorScheme::chain;
    if (name == "position" || name == "rainbow") return ColorScheme::position;
    if (name == "value") return ColorScheme::value;
    return std::nullopt;
}

/** Writes a setting value given as text into JSON: a number, list or word. */
auto json_value(std::string_view value) -> std::string {
    const std::string text(value);
    char* end = nullptr;
    (void)std::strtod(text.c_str(), &end);
    const bool is_number = !text.empty() && end == text.c_str() + text.size();
    const bool is_json =
        !text.empty() && (text.front() == '[' || text.front() == '{');
    return is_number || is_json ? text : "\"" + text + "\"";
}

/** Returns `{"a": {"b": value}}` for the key "a.b". */
auto nested_json(std::string_view key, std::string_view value) -> std::string {
    std::string json;
    int depth = 0;
    std::size_t start = 0;
    while (start <= key.size()) {
        std::size_t dot_at = key.find('.', start);
        if (dot_at == std::string_view::npos) dot_at = key.size();
        json += "{\"" + std::string(key.substr(start, dot_at - start)) + "\": ";
        ++depth;
        start = dot_at + 1;
    }
    return json + json_value(value) +
           std::string(static_cast<std::size_t>(depth), '}');
}

}  // namespace

/*===========================================================================
 *  Structure and frames
 *==========================================================================*/

void Viewer::load_structure(std::string_view text) {
    Structure structure = parse_structure(text);
    // A selection in the style rules may name a selection of the old
    // structure; those are gone, so build the display before committing.
    Display display = display_from_styles(structure, settings_);
    structure_ = std::move(structure);
    display_ = std::move(display);
    named_.clear();
    frame_ = 0;
    is_scene_stale_ = true;
    is_view_unset_ = true;
}

void Viewer::add_frames(std::string_view text) {
    append_frames(structure_, parse_structure(text));
}

auto Viewer::frame_count() const -> int {
    return static_cast<int>(structure_.frames.size());
}

void Viewer::set_frame(int frame) {
    show_frame(structure_, frame);
    frame_ = frame;
    is_scene_stale_ = true;
}

/*===========================================================================
 *  Settings
 *==========================================================================*/

void Viewer::set_settings_json(std::string_view json) {
    Settings settings = settings_from_json(json);
    display_ = display_from_styles(structure_, settings, named_);
    settings_ = std::move(settings);
    is_scene_stale_ = true;
}

auto Viewer::settings_json() const -> std::string {
    return settings_to_json(settings_);
}

void Viewer::set_option(std::string_view key, std::string_view value,
                        std::string_view expression) {
    const std::vector<std::string> size_options = style_size_options();
    const bool is_size_option =
        std::find(size_options.begin(), size_options.end(), key) !=
        size_options.end();
    if (is_size_option) {
        restyle(display_, mask_of(expression.empty() ? "all" : expression),
                nested_json(key, value));
    } else if (!expression.empty()) {
        std::string valid;
        for (const std::string& option : size_options) valid += " " + option;
        throw std::invalid_argument(
            "'" + std::string(key) +
            "' applies to the whole image, not to a selection; the options "
            "a selection can have are:" +
            valid);
    } else {
        update_settings_from_json(settings_, nested_json(key, value));
        const bool replaces_rules = key == "styles";
        if (replaces_rules)
            display_ = display_from_styles(structure_, settings_, named_);
    }
    is_scene_stale_ = true;
}

void Viewer::set_residue_values(std::vector<float> values) {
    if (!values.empty() && values.size() != structure_.residues.size()) {
        throw std::invalid_argument(
            "residue values: got " + std::to_string(values.size()) +
            " but the structure has " +
            std::to_string(structure_.residues.size()) + " residues");
    }
    structure_.residue_values = std::move(values);
    is_scene_stale_ = true;
}

/*===========================================================================
 *  Selecting and editing
 *==========================================================================*/

auto Viewer::mask_of(std::string_view expression) const -> AtomMask {
    return Selection(expression).select(structure_, named_);
}

void Viewer::highlight(const std::string& selection_name) {
    display_.highlighted = named_.at(selection_name);
    is_scene_stale_ = true;
}

auto Viewer::select(std::string_view name, std::string_view expression) -> int {
    const bool is_plain_name =
        !name.empty() &&
        name.find_first_of(" \t,+()!&|/") == std::string_view::npos;
    if (!is_plain_name) {
        throw std::invalid_argument("'" + std::string(name) +
                                    "' cannot name a selection: use one word");
    }
    if (is_selection_word(name)) {
        throw std::invalid_argument("'" + std::string(name) +
                                    "' is a selection word; pick another name");
    }
    AtomMask mask = mask_of(expression);
    const int count = count_selected(mask);
    named_[std::string(name)] = std::move(mask);
    highlight(std::string(name));
    return count;
}

auto Viewer::count_atoms(std::string_view expression) const -> int {
    return count_selected(mask_of(expression));
}

void Viewer::deselect() {
    display_.highlighted.clear();
    is_scene_stale_ = true;
}

void Viewer::delete_selection(std::string_view name) {
    const auto found = named_.find(name);
    if (found == named_.end()) return;
    named_.erase(found);
    deselect();
}

auto Viewer::selection_names() const -> std::vector<std::string> {
    std::vector<std::string> names;
    for (const auto& [name, mask] : named_) names.push_back(name);
    return names;
}

void Viewer::show(Representation representation, std::string_view expression) {
    rna_render::show(display_, mask_of(expression), representation);
    is_scene_stale_ = true;
}

void Viewer::hide(std::optional<Representation> representation,
                  std::string_view expression) {
    rna_render::hide(display_, mask_of(expression), representation);
    is_scene_stale_ = true;
}

void Viewer::color(std::string_view color, std::string_view expression) {
    const std::optional<ColorScheme> scheme = scheme_named(color);
    const Color uniform = scheme.has_value() ? Color{} : parse_color(color);
    recolor(display_, mask_of(expression),
            scheme.value_or(ColorScheme::uniform), uniform);
    is_scene_stale_ = true;
}

auto Viewer::remove(std::string_view expression) -> int {
    const AtomMask is_removed = mask_of(expression);
    const int count = count_selected(is_removed);
    if (count == static_cast<int>(structure_.atoms.size())) {
        throw std::invalid_argument(
            "remove would delete every atom; load another structure instead");
    }
    remove_atoms(structure_, is_removed);
    drop_removed(display_.atoms, is_removed);
    drop_removed(display_.highlighted, is_removed);
    for (auto& [name, mask] : named_) drop_removed(mask, is_removed);
    is_scene_stale_ = true;
    return count;
}

auto Viewer::pick(int column, int row) -> int {
    rebuild_scene_if_stale();
    return renderer_.pick(scene_, camera_, settings_, {column, row});
}

auto Viewer::click(int column, int row) -> std::string {
    const int atom = pick(column, row);
    if (atom < 0) {
        deselect();
        return "";
    }
    const Residue& residue =
        structure_.residues[structure_.atoms[atom].residue_index];
    AtomMask& selected = named_[clicked_selection];
    selected.resize(structure_.atoms.size(), 0);
    const auto first = selected.begin() + residue.first_atom;
    const bool was_selected = std::all_of(first, first + residue.atom_count,
                                          [](char flag) { return flag != 0; });
    std::fill(first, first + residue.atom_count, was_selected ? 0 : 1);
    highlight(clicked_selection);
    return atom_label(atom);
}

auto Viewer::atom_label(int atom_index) const -> std::string {
    const Atom& atom =
        structure_.atoms.at(static_cast<std::size_t>(atom_index));
    const Residue& residue = structure_.residues[atom.residue_index];
    return structure_.chains[residue.chain_index].id + "/" + residue.name +
           "`" + std::to_string(residue.number) + "/" + atom.name;
}

auto Viewer::run(std::string_view commands) -> std::string {
    return run_commands(*this, commands);
}

/*===========================================================================
 *  View
 *==========================================================================*/

void Viewer::rotate(float degrees_x, float degrees_y, float degrees_z) {
    rebuild_scene_if_stale();
    const Mat3 turn =
        rotation_about({0, 0, 1}, degrees_z * radians_per_degree) *
        rotation_about({0, 1, 0}, degrees_y * radians_per_degree) *
        rotation_about({1, 0, 0}, degrees_x * radians_per_degree);
    camera_.rotation = turn * camera_.rotation;
}

void Viewer::zoom(float factor) {
    if (!(factor > 0.0F)) {
        throw std::invalid_argument("zoom factor must be > 0");
    }
    rebuild_scene_if_stale();
    camera_.view_radius /= factor;
}

void Viewer::pan(float pixels_right, float pixels_down) {
    rebuild_scene_if_stale();
    const float angstroms_per_pixel =
        2.0F * camera_.view_radius /
        static_cast<float>(std::min(settings_.width, settings_.height));
    const Vec3 shift_in_view = {-pixels_right * angstroms_per_pixel,
                                pixels_down * angstroms_per_pixel, 0.0F};
    camera_.center =
        camera_.center + transposed(camera_.rotation) * shift_in_view;
}

void Viewer::reset_view() {
    is_view_unset_ = true;
    rebuild_scene_if_stale();
}

void Viewer::center_on(std::string_view expression) {
    const std::vector<Vec3> positions =
        positions_of(structure_, mask_of(expression));
    rebuild_scene_if_stale();
    camera_.center = box_center(positions);
}

void Viewer::zoom_to(std::string_view expression) {
    const std::vector<Vec3> positions =
        positions_of(structure_, mask_of(expression));
    rebuild_scene_if_stale();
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
    const Vec3 toward_viewer = cross(longest, second);
    zoom_to(expression);
    // Rows are the structure directions that land on screen x, y and z.
    camera_.rotation = {{longest.x, longest.y, longest.z, second.x, second.y,
                         second.z, toward_viewer.x, toward_viewer.y,
                         toward_viewer.z}};
}

auto Viewer::view() -> std::array<float, 13> {
    rebuild_scene_if_stale();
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
    rebuild_scene_if_stale();
    std::copy_n(values.begin(), 9, camera_.rotation.m.begin());
    camera_.center = {values[9], values[10], values[11]};
    camera_.view_radius = values[12];
}

auto Viewer::render(RenderQuality quality) -> const Image& {
    rebuild_scene_if_stale();
    if (quality == RenderQuality::full) {
        return renderer_.render(scene_, camera_, settings_);
    }
    Settings fast = settings_;
    fast.supersample = 1;
    return renderer_.render(scene_, camera_, fast);
}

void Viewer::rebuild_scene_if_stale() {
    if (is_scene_stale_) {
        scene_ = build_scene(structure_, display_, settings_);
        is_scene_stale_ = false;
    }
    if (is_view_unset_) {
        camera_ = fit_camera(scene_);
        // With everything hidden there is nothing to fit yet: fit when
        // something is first shown.
        const bool is_empty = scene_.spheres.empty() &&
                              scene_.cylinders.empty() &&
                              scene_.triangles.empty();
        is_view_unset_ = is_empty;
    }
}

}  // namespace rna_render
