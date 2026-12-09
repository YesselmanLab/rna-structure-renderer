/**
 * @file viewer.cpp
 * @brief Viewer: what is loaded, how it is displayed and what is selected.
 *
 * The camera and the moving of objects are in viewer_view.cpp, the JSON
 * descriptions in viewer_report.cpp.
 */

#include "rna_render/viewer.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <stdexcept>
#include <utility>

#include "rna_render/commands.hpp"

namespace rna_render {

namespace {

// The selection a mouse click edits, as in PyMOL.
constexpr const char* clicked_selection = "sele";
constexpr std::size_t max_undo_points = 30;

/**
 * Returns the index of the object called @p name.
 *
 * @throws std::invalid_argument naming the objects when there is none.
 */
auto object_index(const Structure& structure, std::string_view name)
    -> std::size_t {
    const int index = find_object(structure, name);
    if (index >= 0) return static_cast<std::size_t>(index);
    std::string known;
    for (const Object& object : structure.objects) known += " " + object.name;
    throw std::invalid_argument("there is no object '" + std::string(name) +
                                "'; the objects are:" + known);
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

/**
 * Turns a wanted object name into one a selection can hold and nothing
 * else has: other characters become `_`, and a number is appended while
 * @p is_taken says the name is in use.
 */
template <class IsTaken>
auto free_name(std::string_view wanted, IsTaken is_taken) -> std::string {
    std::string base;
    for (const char c : wanted) {
        // ASCII only: isalnum() accepts bytes past 127 in some locales,
        // which would keep half of a UTF-8 character.
        const bool is_ascii = static_cast<unsigned char>(c) < 0x80;
        const bool is_plain =
            is_ascii &&
            (std::isalnum(static_cast<unsigned char>(c)) != 0 ||
             std::string_view("_.-").find(c) != std::string_view::npos);
        base.push_back(is_plain ? c : '_');
    }
    if (base.empty()) base = "structure";
    std::string name = base;
    for (int number = 2; is_taken(name); ++number) {
        name = base + "_" + std::to_string(number);
    }
    return name;
}

/** Reports whether a mask selects any atom; an empty mask selects none. */
auto has_any(const AtomMask& mask) -> bool {
    return std::any_of(mask.begin(), mask.end(),
                       [](char flag) { return flag != 0; });
}

/**
 * Gives tagged shapes the pick ids a click reports: -2 - n, where n is the
 * place of (group, tag) in @p tags. Shapes that share a tag share an id.
 */
void assign_pick_ids(Shapes& shapes, const std::string& group,
                     std::vector<std::pair<std::string, int>>& tags) {
    std::map<int, int> id_of_tag;
    const auto pick_id = [&](int tag) {
        if (tag < 0) return -1;
        const int next_id = -2 - static_cast<int>(tags.size());
        const auto [entry, is_new] = id_of_tag.try_emplace(tag, next_id);
        if (is_new) tags.emplace_back(group, tag);
        return entry->second;
    };
    for (Sphere& sphere : shapes.spheres) sphere.atom = pick_id(sphere.atom);
    for (Cylinder& cylinder : shapes.cylinders) {
        cylinder.atom = pick_id(cylinder.atom);
    }
    for (Triangle& triangle : shapes.triangles) {
        triangle.atom = pick_id(triangle.atom);
    }
}

}  // namespace

/*===========================================================================
 *  Structures and frames
 *==========================================================================*/

void Viewer::load_structure(std::string_view text, std::string_view name) {
    Structure structure =
        parse_structure(text, free_name(name, [](const std::string& candidate) {
                            return is_selection_word(candidate);
                        }));
    // The style rules cannot name selections of the old structures: those
    // are gone, so the display is built before anything is replaced.
    Display display = display_from_styles(structure, settings_);
    structure_ = std::move(structure);
    display_ = std::move(display);
    named_.clear();
    undo_points_.clear();
    redo_points_.clear();
    frame_ = 0;
    hovered_range_ = {};
    is_scene_stale_ = true;
    is_view_unset_ = true;
}

auto Viewer::add_structure(std::string_view text, std::string_view name)
    -> std::string {
    const std::string unique =
        free_name(name, [this](const std::string& candidate) {
            return is_selection_word(candidate) ||
                   named_.count(candidate) != 0 ||
                   find_object(structure_, candidate) >= 0;
        });
    if (structure_.objects.empty()) {
        load_structure(text, unique);
        return unique;
    }
    Structure added = parse_structure(text, unique);
    save_undo_point();
    const std::size_t old_atom_count = structure_.atoms.size();
    append_structure(structure_, std::move(added));
    try {
        extend_display(display_, structure_, settings_, named_);
    } catch (const std::invalid_argument&) {
        // Take the new object out again, so a failed add changes nothing.
        AtomMask is_new(structure_.atoms.size(), 1);
        std::fill_n(is_new.begin(), old_atom_count, 0);
        remove_atoms(structure_, is_new);
        undo_points_.pop_back();
        throw;
    }
    for (auto& [selection_name, mask] : named_) {
        mask.resize(structure_.atoms.size(), 0);
    }
    place_atoms();
    return unique;
}

void Viewer::add_frames(std::string_view text, std::string_view object_name) {
    if (structure_.objects.empty()) {
        throw std::invalid_argument("load a structure before adding frames");
    }
    const std::string_view target =
        object_name.empty() ? std::string_view(structure_.objects.back().name)
                            : object_name;
    append_frames(structure_,
                  static_cast<int>(object_index(structure_, target)),
                  parse_structure(text));
}

auto Viewer::frame_count() const -> int {
    return rna_render::frame_count(structure_);
}

void Viewer::set_frame(int frame) {
    show_frame(structure_, frame);
    frame_ = frame;
    is_scene_stale_ = true;
}

void Viewer::place_atoms() {
    if (!structure_.objects.empty()) show_frame(structure_, frame_);
    is_scene_stale_ = true;
}

auto Viewer::object_named(std::string_view name) -> Object& {
    return structure_.objects[object_index(structure_, name)];
}

auto Viewer::object_named(std::string_view name) const -> const Object& {
    return structure_.objects[object_index(structure_, name)];
}

/*===========================================================================
 *  Settings
 *==========================================================================*/

void Viewer::set_settings_json(std::string_view json) {
    Settings settings = settings_from_json(json);
    Display display = display_from_styles(structure_, settings, named_);
    save_undo_point();
    display_ = std::move(display);
    settings_ = std::move(settings);
    hovered_range_ = {};
    is_scene_stale_ = true;
}

auto Viewer::settings_json() const -> std::string {
    return settings_to_json(settings_);
}

void Viewer::set_option(std::string_view key, std::string_view value,
                        std::string_view expression) {
    save_undo_point();
    try {
        apply_option(key, value, expression);
    } catch (const std::invalid_argument&) {
        undo_points_.pop_back();  // nothing changed
        throw;
    }
    is_scene_stale_ = true;
}

void Viewer::apply_option(std::string_view key, std::string_view value,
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
        if (replaces_rules) {
            display_ = display_from_styles(structure_, settings_, named_);
        }
    }
}

void Viewer::resize(int width, int height) {
    Settings resized = settings_;
    resized.width = width;
    resized.height = height;
    check_settings(resized);
    settings_ = std::move(resized);
}

void Viewer::release_buffers() {
    renderer_.release_buffers();
    cell_renderer_.release_buffers();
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
    are_marks_stale_ = true;
}

auto Viewer::select(std::string_view name, std::string_view expression) -> int {
    const bool is_plain_name =
        !name.empty() &&
        name.find_first_of(" \t,+()!&|/") == std::string_view::npos;
    if (!is_plain_name) {
        throw std::invalid_argument("'" + std::string(name) +
                                    "' cannot name a selection: use one word");
    }
    const bool is_in_use =
        is_selection_word(name) || find_object(structure_, name) >= 0;
    if (is_in_use) {
        throw std::invalid_argument(
            "'" + std::string(name) +
            "' is a selection word or an object; pick another name");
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
    are_marks_stale_ = true;
}

void Viewer::delete_named(std::string_view name) {
    const auto found = named_.find(name);
    if (found != named_.end()) {
        named_.erase(found);
        deselect();
        return;
    }
    if (find_object(structure_, name) < 0) {
        throw std::invalid_argument("nothing is called '" + std::string(name) +
                                    "': it is no selection and no object");
    }
    (void)remove(name);  // an object's name selects its atoms; undoable
}

auto Viewer::selection_names() const -> std::vector<std::string> {
    std::vector<std::string> names;
    for (const auto& [name, mask] : named_) names.push_back(name);
    return names;
}

void Viewer::show(Representation representation, std::string_view expression) {
    const AtomMask mask = mask_of(expression);
    save_undo_point();
    rna_render::show(display_, mask, representation);
    is_scene_stale_ = true;
}

void Viewer::show_only(Representation representation,
                       std::string_view expression) {
    const AtomMask mask = mask_of(expression);
    save_undo_point();
    rna_render::hide(display_, mask, std::nullopt);
    rna_render::show(display_, mask, representation);
    is_scene_stale_ = true;
}

void Viewer::hide(std::optional<Representation> representation,
                  std::string_view expression) {
    const AtomMask mask = mask_of(expression);
    save_undo_point();
    rna_render::hide(display_, mask, representation);
    is_scene_stale_ = true;
}

void Viewer::disable(std::string_view expression) {
    const AtomMask mask = mask_of(expression);
    save_undo_point();
    display_.hidden.resize(mask.size(), 0);
    for (std::size_t i = 0; i < mask.size(); ++i) {
        if (mask[i] != 0) display_.hidden[i] = 1;
    }
    is_scene_stale_ = true;
}

void Viewer::enable(std::string_view expression) {
    const AtomMask mask = mask_of(expression);
    if (display_.hidden.empty()) return;
    save_undo_point();
    for (std::size_t i = 0; i < mask.size(); ++i) {
        if (mask[i] != 0) display_.hidden[i] = 0;
    }
    if (!has_any(display_.hidden)) display_.hidden.clear();
    is_scene_stale_ = true;
}

void Viewer::color(std::string_view color, std::string_view expression) {
    const std::optional<ColorScheme> scheme = scheme_named(color);
    const Color uniform = scheme.has_value() ? Color{} : parse_color(color);
    const AtomMask mask = mask_of(expression);
    save_undo_point();
    recolor(display_, mask, scheme.value_or(ColorScheme::uniform), uniform);
    is_scene_stale_ = true;
}

void Viewer::color_residues(std::string_view expression,
                            const std::vector<std::string>& colors) {
    const AtomMask selected = mask_of(expression);
    // The atoms of the residues that take each distinct color.
    std::map<std::string, AtomMask, std::less<>> atoms_of_color;
    std::size_t residue_count = 0;
    for (const Residue& residue : structure_.residues) {
        const auto first = selected.begin() + residue.first_atom;
        const bool is_selected =
            std::any_of(first, first + residue.atom_count,
                        [](char flag) { return flag != 0; });
        if (!is_selected) continue;
        const std::size_t position = residue_count++;
        if (position >= colors.size() || colors[position].empty()) continue;
        AtomMask& mask = atoms_of_color[colors[position]];
        mask.resize(selected.size(), 0);
        std::fill_n(mask.begin() + residue.first_atom, residue.atom_count, 1);
    }
    if (residue_count != colors.size()) {
        throw std::invalid_argument(
            "color_residues: " + std::to_string(colors.size()) +
            " colors for " + std::to_string(residue_count) + " residues");
    }
    Display recolored = display_;  // so one bad color changes nothing
    for (const auto& [color, mask] : atoms_of_color) {
        const std::optional<ColorScheme> scheme = scheme_named(color);
        const Color uniform = scheme.has_value() ? Color{} : parse_color(color);
        recolor(recolored, mask, scheme.value_or(ColorScheme::uniform),
                uniform);
    }
    save_undo_point();
    display_ = std::move(recolored);
    is_scene_stale_ = true;
}

auto Viewer::remove(std::string_view expression) -> int {
    const AtomMask is_removed = mask_of(expression);
    const int count = count_selected(is_removed);
    if (count == 0) return 0;
    save_undo_point();
    remove_atoms(structure_, is_removed);
    // Every per-atom list loses the entries of the atoms that went; the
    // optional ones are either empty or hold one entry per atom.
    erase_flagged(display_.atoms, is_removed.data());
    erase_flagged(display_.hidden, is_removed.data());
    erase_flagged(display_.highlighted, is_removed.data());
    for (auto& [name, mask] : named_) erase_flagged(mask, is_removed.data());
    clear_hover();
    // The object with the most frames may be the one that went.
    frame_ = std::clamp(frame_, 0, std::max(frame_count() - 1, 0));
    place_atoms();
    return count;
}

/*===========================================================================
 *  Undo
 *==========================================================================*/

auto Viewer::snapshot() const -> Snapshot {
    return {structure_, settings_, display_, named_, frame_};
}

void Viewer::restore(Snapshot&& saved) {
    // The image size belongs to the window, not to the edits.
    saved.settings.width = settings_.width;
    saved.settings.height = settings_.height;
    structure_ = std::move(saved.structure);
    settings_ = std::move(saved.settings);
    display_ = std::move(saved.display);
    named_ = std::move(saved.named);
    frame_ = saved.frame;
    display_.hovered.clear();
    hovered_range_ = {};
    is_scene_stale_ = true;
}

void Viewer::save_undo_point() {
    undo_points_.push_back(snapshot());
    if (undo_points_.size() > max_undo_points) {
        undo_points_.erase(undo_points_.begin());
    }
    redo_points_.clear();
}

auto Viewer::undo() -> bool {
    if (undo_points_.empty()) return false;
    redo_points_.push_back(snapshot());
    restore(std::move(undo_points_.back()));
    undo_points_.pop_back();
    return true;
}

auto Viewer::redo() -> bool {
    if (redo_points_.empty()) return false;
    undo_points_.push_back(snapshot());
    restore(std::move(redo_points_.back()));
    redo_points_.pop_back();
    return true;
}

auto Viewer::run(std::string_view commands) -> std::string {
    return run_commands(*this, commands);
}

void Viewer::set_shapes(std::string_view group, std::string_view json) {
    Shapes shapes = shapes_from_json(json);
    const bool is_empty = shapes.spheres.empty() && shapes.cylinders.empty() &&
                          shapes.triangles.empty();
    const auto found = shape_groups_.find(group);
    if (found != shape_groups_.end()) shape_groups_.erase(found);
    if (!is_empty) shape_groups_.emplace(std::string(group), std::move(shapes));
    is_scene_stale_ = true;
}

/*===========================================================================
 *  Pointer
 *==========================================================================*/

auto Viewer::pick_id(int column, int row) -> int {
    rebuild_scene_if_stale();
    if (!is_grid()) {
        return renderer_.pick(scene_, camera_, settings_, {column, row});
    }
    const int cell = cell_at({column, row});
    if (cell < 0) return -1;
    const CellView view = cell_view(static_cast<std::size_t>(cell));
    return cell_renderer_.pick(
        cell_scenes_[static_cast<std::size_t>(cell)], view.camera,
        view.settings, {column - view.corner.column, row - view.corner.row});
}

auto Viewer::pick(int column, int row) -> int {
    return std::max(pick_id(column, row), -1);
}

auto Viewer::unit_at(int atom_index) const -> AtomRange {
    const Atom& atom = structure_.atoms[atom_index];
    const Residue& residue = structure_.residues[atom.residue_index];
    switch (settings_.pick_level) {
        case PickLevel::atom:
            return {atom_index, atom_index + 1};
        case PickLevel::residue:
            return {residue.first_atom,
                    residue.first_atom + residue.atom_count};
        case PickLevel::chain:
            return chain_atoms(structure_, atom.residue_index);
        case PickLevel::object: {
            const Object& object =
                structure_.objects[structure_.chains[residue.chain_index]
                                       .object_index];
            return {object.first_atom, object.first_atom + object.atom_count};
        }
    }
    return {};
}

auto Viewer::click(int column, int row) -> std::string {
    const int id = pick_id(column, row);
    const bool is_background = id == -1;
    if (is_background) {
        named_.erase(clicked_selection);
        deselect();
    }
    if (id < 0) return "";  // background, or a shape that is not an atom
    const AtomRange unit = unit_at(id);
    AtomMask& selected = named_[clicked_selection];
    selected.resize(structure_.atoms.size(), 0);
    const auto first = selected.begin() + unit.first;
    const auto end = selected.begin() + unit.end;
    const bool was_selected =
        std::all_of(first, end, [](char flag) { return flag != 0; });
    std::fill(first, end, was_selected ? 0 : 1);
    highlight(clicked_selection);
    return atom_label(id);
}

auto Viewer::select_box(Pixel corner, Pixel opposite) -> int {
    const std::vector<ImagePoint> points = atom_image_points();
    const auto left =
        static_cast<float>(std::min(corner.column, opposite.column));
    const auto right =
        static_cast<float>(std::max(corner.column, opposite.column) + 1);
    const auto top = static_cast<float>(std::min(corner.row, opposite.row));
    const auto bottom =
        static_cast<float>(std::max(corner.row, opposite.row) + 1);
    const auto is_inside = [&](ImagePoint at) {
        return at.column >= left && at.column <= right && at.row >= top &&
               at.row <= bottom;
    };
    AtomMask& selected = named_[clicked_selection];
    selected.resize(structure_.atoms.size(), 0);
    for (std::size_t i = 0; i < structure_.atoms.size(); ++i) {
        const bool is_hidden =
            !display_.hidden.empty() && display_.hidden[i] != 0;
        const std::array<std::uint8_t, representation_count>& styles =
            display_.atoms[i].style;
        const bool is_drawn =
            !is_hidden &&
            std::any_of(styles.begin(), styles.end(),
                        [](std::uint8_t style) { return style != 0; });
        // An atom already taken brought its whole unit with it.
        if (!is_drawn || selected[i] != 0) continue;
        if (!is_inside(points[i])) continue;
        const AtomRange unit = unit_at(static_cast<int>(i));
        std::fill(selected.begin() + unit.first, selected.begin() + unit.end,
                  1);
    }
    highlight(clicked_selection);
    return count_selected(selected);
}

auto Viewer::hover(int column, int row) -> bool {
    const int id = pick_id(column, row);
    return set_hovered(id >= 0 ? unit_at(id) : AtomRange{});
}

auto Viewer::set_hovered(AtomRange range) -> bool {
    const bool is_unchanged =
        range.first == hovered_range_.first && range.end == hovered_range_.end;
    if (is_unchanged) return false;
    hovered_range_ = range;
    display_.hovered.clear();
    if (range.end > range.first) {
        display_.hovered.assign(structure_.atoms.size(), 0);
        std::fill(display_.hovered.begin() + range.first,
                  display_.hovered.begin() + range.end, 1);
    }
    are_marks_stale_ = true;
    return true;
}

void Viewer::hover_atoms(std::string_view expression) {
    display_.hovered = mask_of(expression);
    // No run of atoms describes a selection, so the next hover() or
    // clear_hover() always counts as a change.
    hovered_range_ = {-1, -1};
    are_marks_stale_ = true;
}

void Viewer::clear_hover() {
    (void)set_hovered({});
}

/*===========================================================================
 *  Rendering
 *==========================================================================*/

auto Viewer::render(RenderQuality quality) -> const Image& {
    rebuild_scene_if_stale();
    if (is_grid()) return render_grid(quality);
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
        add_extra_shapes();
        cell_scenes_.clear();
        if (is_grid()) split_scene_by_object();
        is_scene_stale_ = false;
        are_marks_stale_ = true;
    }
    if (are_marks_stale_) refresh_marks();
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

void Viewer::add_extra_shapes() {
    shape_tags_.clear();
    if (shape_groups_.empty()) return;
    for (const auto& [group, shapes] : shape_groups_) {
        Shapes with_ids = shapes;
        assign_pick_ids(with_ids, group, shape_tags_);
        add_shapes(scene_, with_ids);
    }
    fit_bounds(scene_);
}

void Viewer::refresh_marks() {
    scene_.atom_marks.clear();
    const auto mark = [this](const AtomMask& mask, std::uint8_t bit) {
        if (!has_any(mask)) return;
        scene_.atom_marks.resize(structure_.atoms.size(), 0);
        for (std::size_t i = 0; i < mask.size(); ++i) {
            if (mask[i] != 0) scene_.atom_marks[i] |= bit;
        }
    };
    mark(display_.highlighted, mark_selected);
    mark(display_.hovered, mark_hovered);
    are_marks_stale_ = false;
}

}  // namespace rna_render
