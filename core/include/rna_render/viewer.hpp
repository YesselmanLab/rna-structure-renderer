#pragma once

/**
 * @file viewer.hpp
 * @brief Structures, their display and a camera: the whole interface the
 *        Python and JavaScript packages wrap.
 *
 * A viewer holds any number of structures ("objects"), each named, each
 * movable as a rigid body. Atoms are chosen with the selection language of
 * selection.hpp, in which an object's name selects its atoms. The same
 * edits are available as PyMOL-style text commands through run()
 * (commands.hpp).
 */

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rna_render/display.hpp"
#include "rna_render/renderer.hpp"
#include "rna_render/scene.hpp"
#include "rna_render/selection.hpp"
#include "rna_render/settings.hpp"
#include "rna_render/structure.hpp"

namespace rna_render {

/** How much work a frame is worth. */
enum class RenderQuality {
    full,  ///< as the settings say
    fast,  ///< one sample per pixel, for frames drawn while the view moves
};

/**
 * A rigid placement as 12 numbers, row by row: each row is three numbers
 * of the rotation matrix followed by one of the translation.
 */
using PlacementNumbers = std::array<float, 12>;

/** Holds structures and renders them; rebuilds the scene only when needed. */
class Viewer {
public:
    /*-----------------------------------------------------------------------
     *  Structures and movie frames
     *----------------------------------------------------------------------*/

    /**
     * Replaces everything loaded with one structure, clears selections and
     * edits, resets the view. Every model of the file becomes a frame.
     *
     * @param text PDB or mmCIF file content.
     * @param name Name for the object; made usable as add_structure() does.
     * @throws std::invalid_argument if @p text holds no atoms.
     */
    void load_structure(std::string_view text,
                        std::string_view name = "structure");

    /**
     * Adds a structure beside those already loaded, as a new object drawn
     * by the style rules of the settings. The view stays as it is.
     *
     * @param name Wanted name. Characters other than letters, digits, `_`,
     *             `.` and `-` become `_`, and a number is appended when the
     *             name is taken or is a word of the selection language.
     * @return The name the object got.
     * @throws std::invalid_argument if @p text holds no atoms.
     */
    auto add_structure(std::string_view text,
                       std::string_view name = "structure") -> std::string;

    /**
     * Appends the models of another file to an object as further frames.
     *
     * @param object_name The object; empty = the one added last.
     * @throws std::invalid_argument if the atom count differs or there is
     *         no such object.
     */
    void add_frames(std::string_view text, std::string_view object_name = {});

    /** Returns the number of frames of the object that has the most. */
    [[nodiscard]] auto frame_count() const -> int;
    [[nodiscard]] auto frame() const -> int { return frame_; }

    /**
     * Shows frame @p frame (from 0); the view and display stay as they are.
     * Objects with fewer frames hold their last one.
     *
     * @throws std::invalid_argument if there is no such frame.
     */
    void set_frame(int frame);

    [[nodiscard]] auto structure() const -> const Structure& {
        return structure_;
    }

    /**
     * Describes what is loaded, as JSON, for building lists and menus:
     * `{"atoms", "frame", "frame_count", "selections": {name: atoms},
     * "objects": [{"name", "atoms", "hidden_atoms", "frames", "select",
     * "chains": [{"chain", "kind", "residues", "atoms", "hidden_atoms",
     * "sequence", "residue_names", "select"}]}]}`.
     *
     * An object's `chains` has one row per chain id and kind of residue
     * (nucleic, protein, water, other). `sequence` is one letter per
     * residue for the polymers, `residue_names` the ligands and ions of an
     * "other" row, `hidden_atoms` how many disable() has hidden, and
     * `select` a selection of exactly that row.
     */
    [[nodiscard]] auto summary_json() const -> std::string;

    /*-----------------------------------------------------------------------
     *  Moving objects
     *----------------------------------------------------------------------*/

    /**
     * Returns where an object sits relative to its file coordinates.
     *
     * @throws std::invalid_argument if there is no such object (as do the
     *         other functions that take an object name).
     */
    [[nodiscard]] auto object_placement(std::string_view name) const
        -> PlacementNumbers;

    /** Places an object: scene position = rotation * file position + shift. */
    void set_object_placement(std::string_view name,
                              const PlacementNumbers& placement);

    /**
     * Slides an object across the screen.
     *
     * @param screen_offset Angstroms to the right, up and toward the viewer.
     */
    void shift_object(std::string_view name, Vec3 screen_offset);

    /** Slides an object by a number of pixels, following the pointer. */
    void move_object(std::string_view name, float pixels_right,
                     float pixels_down);

    /**
     * Turns an object about its own center.
     *
     * @param degrees Angles about the screen's x, then y, then z axis.
     */
    void turn_object(std::string_view name, Vec3 degrees);

    /*-----------------------------------------------------------------------
     *  Settings
     *----------------------------------------------------------------------*/

    /**
     * Replaces the settings; keys left out return to their defaults. The
     * display starts over from the new style rules, discarding edits.
     *
     * @throws std::invalid_argument naming the bad key or value; nothing is
     *         changed then.
     */
    void set_settings_json(std::string_view json);

    /** Returns every setting in use, as JSON. */
    [[nodiscard]] auto settings_json() const -> std::string;

    /**
     * Sets one option, globally or for a selection (PyMOL's `set`).
     *
     * @param key        A setting, with dots for nesting
     *                   ("outline.width_pixels"), or a size or option of a
     *                   style ("stick_radius", "tube_radius", "base_style").
     * @param value      The value as text: a number, a word or a color.
     * @param expression Atoms to change; empty = all. Only style options
     *                   can be set for a selection.
     * @throws std::invalid_argument on an unknown key or bad value.
     */
    void set_option(std::string_view key, std::string_view value,
                    std::string_view expression = {});

    /**
     * Changes the image size, keeping everything else.
     *
     * @throws std::invalid_argument if a side is outside 1..16384.
     */
    void resize(int width, int height);

    /** Frees the working memory of drawing; see Renderer::release_buffers. */
    void release_buffers();

    /**
     * Sets the number per residue that the "value" color scheme draws.
     *
     * @param values One entry per residue in file order, NaN for no data;
     *               empty clears them.
     * @throws std::invalid_argument if the count is not the residue count.
     */
    void set_residue_values(std::vector<float> values);

    /*-----------------------------------------------------------------------
     *  Selecting and editing
     *----------------------------------------------------------------------*/

    /**
     * Saves a selection under a name and highlights it.
     *
     * @return The number of atoms selected.
     * @throws std::invalid_argument if @p expression cannot be read or
     *         @p name is a word of the selection language or an object.
     */
    auto select(std::string_view name, std::string_view expression) -> int;

    /** Returns how many atoms @p expression selects. */
    [[nodiscard]] auto count_atoms(std::string_view expression) const -> int;

    /** Removes the highlight; the named selections stay. */
    void deselect();

    /**
     * Forgets a named selection, or removes an object with its atoms.
     *
     * @throws std::invalid_argument if nothing has that name.
     */
    void delete_named(std::string_view name);

    [[nodiscard]] auto selection_names() const -> std::vector<std::string>;

    /** The saved selections, for evaluating a Selection by hand. */
    [[nodiscard]] auto named_selections() const -> const NamedSelections& {
        return named_;
    }

    /** Draws the selected atoms in a representation, on top of what shows. */
    void show(Representation representation, std::string_view expression);

    /** Draws the selected atoms in one representation only (PyMOL's `as`). */
    void show_only(Representation representation, std::string_view expression);

    /** Hides one representation of the selected atoms, or all of them. */
    void hide(std::optional<Representation> representation,
              std::string_view expression);

    /**
     * Stops drawing the selected atoms without changing how they look, so
     * enable() brings them back as they were.
     */
    void disable(std::string_view expression);

    /** Draws atoms again that disable() hid. */
    void enable(std::string_view expression);

    /**
     * Colors the selected atoms.
     *
     * @param color A color ("red", "#3050f8") or a scheme: element,
     *              nucleotide, chain, position, value.
     */
    void color(std::string_view color, std::string_view expression);

    /**
     * Colors many residues in one step: the residues that hold a selected
     * atom, in the order of the structure, each with its own color.
     *
     * @param colors One entry per such residue, as for color(); an empty
     *               entry leaves its residue as it is.
     * @throws std::invalid_argument if the count differs or a color is bad.
     */
    void color_residues(std::string_view expression,
                        const std::vector<std::string>& colors);

    /**
     * Deletes the selected atoms from the structure, in every frame.
     *
     * @return The number of atoms deleted.
     */
    auto remove(std::string_view expression) -> int;

    /**
     * Returns where each object is drawn when the `layout` setting is
     * "grid", for an application to write names over the cells:
     * `[{"name", "left", "top", "width", "height"}, ...]` in pixels, or `[]`
     * in the overlay layout. In the grid every object is fitted to its own
     * cell and all turn and zoom together; sliding the view does nothing and
     * shapes added with set_shapes() are not drawn.
     */
    [[nodiscard]] auto grid_cells_json() -> std::string;

    /*-----------------------------------------------------------------------
     *  Undo
     *----------------------------------------------------------------------*/

    /**
     * Remembers the structures, their display, the selections and the
     * settings as they are now, for undo() to return to. The editing
     * functions (add_structure, delete_named, remove, show, hide, disable,
     * enable, color, set_option, set_settings_json) call it themselves.
     * The functions that move an object do not, because a drag calls them
     * many times: call this once before a move. The last 30 points are kept.
     */
    void save_undo_point();

    /**
     * Returns to the last undo point. The view and image size stay.
     *
     * @return Whether there was one.
     */
    auto undo() -> bool;

    /** Takes back the last undo(); returns whether there was one. */
    auto redo() -> bool;

    /**
     * Runs PyMOL-style commands; see commands.hpp for the list.
     *
     * @param commands One command per line, or separated by `;`.
     * @return What the commands reported, one line each.
     * @throws std::invalid_argument on an unknown command or bad argument;
     *         commands before it have already run.
     */
    auto run(std::string_view commands) -> std::string;

    /**
     * Replaces a named group of extra shapes: markers, axes, paths.
     *
     * @param group Any name; each group is replaced as a whole.
     * @param json  Shapes as shapes_from_json() reads them; one with no
     *              shapes removes the group.
     * @throws std::invalid_argument on an unknown key or a bad value.
     */
    void set_shapes(std::string_view group, std::string_view json);

    /*-----------------------------------------------------------------------
     *  Pointer: what is at a pixel (column from the left, row from the top)
     *----------------------------------------------------------------------*/

    /** Returns the atom drawn at a pixel, or -1. */
    [[nodiscard]] auto pick(int column, int row) -> int;

    /**
     * Describes what is drawn at a pixel, as JSON: `{"kind": "none"}`,
     * `{"kind": "shape", "group", "tag"}` for a tagged extra shape, or
     * `{"kind": "atom", ...}` with the keys of atom_json().
     */
    [[nodiscard]] auto pick_json(int column, int row) -> std::string;

    /**
     * Acts as a mouse click at a pixel, the way PyMOL's does: adds what is
     * under it (an atom, residue, chain or object, by the `pick_level`
     * setting) to the selection "sele", or takes it out if it was in; a
     * click on the background removes the highlight.
     *
     * @return The clicked atom's label, or "" for anything else.
     */
    auto click(int column, int row) -> std::string;

    /**
     * Adds everything drawn inside a rectangle of the image to the
     * selection "sele": every atom whose center lies in it, widened to its
     * residue, chain or object by `pick_level`. Atoms behind others count.
     *
     * @param corner   One corner of the rectangle.
     * @param opposite The opposite corner, in any order.
     * @return The number of atoms "sele" holds afterwards.
     */
    auto select_box(Pixel corner, Pixel opposite) -> int;

    /**
     * Marks what is under the pointer (by `pick_level`) with the hover
     * highlight; a pixel off the image or on the background clears it.
     *
     * @return Whether the mark changed, that is, whether to redraw.
     */
    auto hover(int column, int row) -> bool;

    /** Marks a selection as hovered, for lists that point at the image. */
    void hover_atoms(std::string_view expression);

    /** Removes the hover mark. */
    void clear_hover();

    /** Returns an atom as "object/chain/resn`resi/name". */
    [[nodiscard]] auto atom_label(int atom_index) const -> std::string;

    /**
     * Describes an atom as JSON: `{"kind": "atom", "atom", "label",
     * "object", "chain", "residue_name", "residue_number", "residue_index",
     * "atom_name", "element" (its symbol), "position": [x, y, z]}`.
     */
    [[nodiscard]] auto atom_json(int atom_index) const -> std::string;

    /*-----------------------------------------------------------------------
     *  View
     *----------------------------------------------------------------------*/

    /** Turns the view about the screen's x, then y, then z axis. */
    void rotate(float degrees_x, float degrees_y, float degrees_z);

    /** Magnifies the view by @p factor (2 = twice as large); must be > 0. */
    void zoom(float factor);

    /** Slides everything across the image by a number of pixels. */
    void pan(float pixels_right, float pixels_down);

    /** Returns to the unrotated view that shows everything drawn. */
    void reset_view();

    /** Centers the view on the selected atoms without changing its size. */
    void center_on(std::string_view expression);

    /** Centers on the selected atoms and sizes the view to just hold them. */
    void zoom_to(std::string_view expression);

    /**
     * Turns the view so the selected atoms' longest dimension runs left to
     * right and their second longest runs up, then zooms to them.
     */
    void orient(std::string_view expression);

    /**
     * Returns the view as 13 numbers, for saving and restoring it later:
     * the rotation matrix row by row (9), the center (3), the view radius.
     * The rows of the matrix are the scene directions of screen right, up
     * and toward the viewer.
     */
    [[nodiscard]] auto view() -> std::array<float, 13>;

    /** Restores a view that view() returned. */
    void set_view(const std::array<float, 13>& values);

    /** Returns where a scene point is drawn, for labels over the image. */
    [[nodiscard]] auto project(Vec3 point) -> ImagePoint;

    /**
     * Returns the scene point drawn at an image point: the reverse of
     * project(), for turning a drag on the image into a move in the scene.
     *
     * @throws std::invalid_argument if a number is not finite.
     */
    [[nodiscard]] auto unproject(ImagePoint point) -> Vec3;

    /** Renders the current view; the image is valid until the next call. */
    auto render(RenderQuality quality = RenderQuality::full) -> const Image&;

private:
    /** Everything undo() restores. */
    struct Snapshot {
        Structure structure;
        Settings settings;
        Display display;
        NamedSelections named;
        int frame = 0;
    };

    /** How one cell of the grid is drawn, and where it goes in the image. */
    struct CellView {
        Camera camera;
        Settings settings;
        Pixel corner;
    };

    [[nodiscard]] auto is_grid() const -> bool;
    void split_scene_by_object();
    [[nodiscard]] auto cell_view(std::size_t index) const -> CellView;
    [[nodiscard]] auto cell_at(Pixel pixel) const -> int;
    auto render_grid(RenderQuality quality) -> const Image&;
    void paste_cell(const Image& cell, Pixel corner);
    [[nodiscard]] auto atom_image_points() -> std::vector<ImagePoint>;
    [[nodiscard]] auto snapshot() const -> Snapshot;
    void apply_option(std::string_view key, std::string_view value,
                      std::string_view expression);
    void restore(Snapshot&& saved);
    [[nodiscard]] auto mask_of(std::string_view expression) const -> AtomMask;
    [[nodiscard]] auto object_named(std::string_view name) -> Object&;
    [[nodiscard]] auto object_named(std::string_view name) const
        -> const Object&;
    [[nodiscard]] auto unit_at(int atom_index) const -> AtomRange;
    [[nodiscard]] auto pick_id(int column, int row) -> int;
    [[nodiscard]] auto angstroms_per_pixel() const -> float;
    auto set_hovered(AtomRange range) -> bool;
    void highlight(const std::string& selection_name);
    void fit_view_if_unset();
    void place_atoms();
    void add_extra_shapes();
    void rebuild_scene_if_stale();
    void refresh_marks();

    Structure structure_;
    Settings settings_;
    Display display_;
    NamedSelections named_;
    std::map<std::string, Shapes, std::less<>> shape_groups_;
    /** The group and tag of pick id -2 - n, for the n-th tagged shape. */
    std::vector<std::pair<std::string, int>> shape_tags_;
    Scene scene_;
    Camera camera_;
    Renderer renderer_;
    /** In the grid layout: the shapes of each object, and their image. */
    std::vector<Scene> cell_scenes_;
    Renderer cell_renderer_;
    Image grid_image_;
    float grid_zoom_ = 1.0F;
    AtomRange hovered_range_;
    std::vector<Snapshot> undo_points_;
    std::vector<Snapshot> redo_points_;
    int frame_ = 0;
    bool is_scene_stale_ = true;
    bool are_marks_stale_ = true;
    bool is_view_unset_ = true;
};

}  // namespace rna_render
