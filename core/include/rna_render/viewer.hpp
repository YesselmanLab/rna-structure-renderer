#pragma once

/**
 * @file viewer.hpp
 * @brief One structure, its display and a camera: the whole interface the
 *        Python and JavaScript packages wrap.
 *
 * Selections are written in the language of selection.hpp. The same edits
 * are available as PyMOL-style text commands through run() (commands.hpp).
 */

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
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

/** Holds a structure and renders it; rebuilds the scene only when needed. */
class Viewer {
public:
    /*-----------------------------------------------------------------------
     *  Structure and movie frames
     *----------------------------------------------------------------------*/

    /**
     * Replaces the structure, clears selections and edits, resets the view.
     * Every model of the file becomes a frame.
     *
     * @param text PDB or mmCIF file content.
     * @throws std::invalid_argument if @p text holds no atoms.
     */
    void load_structure(std::string_view text);

    /**
     * Appends the models of another file as further frames.
     *
     * @throws std::invalid_argument if its atom count differs.
     */
    void add_frames(std::string_view text);

    [[nodiscard]] auto frame_count() const -> int;
    [[nodiscard]] auto frame() const -> int { return frame_; }

    /**
     * Shows frame @p frame (from 0); the view and display stay as they are.
     *
     * @throws std::invalid_argument if there is no such frame.
     */
    void set_frame(int frame);

    [[nodiscard]] auto structure() const -> const Structure& {
        return structure_;
    }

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
     *         @p name is a word of the selection language.
     */
    auto select(std::string_view name, std::string_view expression) -> int;

    /** Returns how many atoms @p expression selects. */
    [[nodiscard]] auto count_atoms(std::string_view expression) const -> int;

    /** Removes the highlight; the named selections stay. */
    void deselect();

    /** Forgets a named selection; unknown names are ignored. */
    void delete_selection(std::string_view name);

    [[nodiscard]] auto selection_names() const -> std::vector<std::string>;

    /** The saved selections, for evaluating a Selection by hand. */
    [[nodiscard]] auto named_selections() const -> const NamedSelections& {
        return named_;
    }

    /** Draws the selected atoms in a representation, on top of what shows. */
    void show(Representation representation, std::string_view expression);

    /** Hides one representation of the selected atoms, or all of them. */
    void hide(std::optional<Representation> representation,
              std::string_view expression);

    /**
     * Colors the selected atoms.
     *
     * @param color A color ("red", "#3050f8") or a scheme: element,
     *              nucleotide, chain, position, value.
     */
    void color(std::string_view color, std::string_view expression);

    /**
     * Deletes the selected atoms from the structure, in every frame.
     *
     * @return The number of atoms deleted.
     */
    auto remove(std::string_view expression) -> int;

    /**
     * Returns the atom drawn at a pixel of the image, or -1.
     *
     * @param column Pixel from the left edge.
     * @param row    Pixel from the top edge.
     */
    [[nodiscard]] auto pick(int column, int row) -> int;

    /**
     * Acts as a mouse click at a pixel, the way PyMOL's does: adds the
     * residue under it to the selection "sele", or takes it out if it was
     * in; a click on the background removes the highlight.
     *
     * @return The clicked atom as "chain/resn`resi/name", or "" for background.
     */
    auto click(int column, int row) -> std::string;

    /** Returns an atom as "chain/resn`resi/name", for example "A/G`12/P". */
    [[nodiscard]] auto atom_label(int atom_index) const -> std::string;

    /**
     * Runs PyMOL-style commands; see commands.hpp for the list.
     *
     * @param commands One command per line, or separated by `;`.
     * @return What the commands reported, one line each.
     * @throws std::invalid_argument on an unknown command or bad argument;
     *         commands before it have already run.
     */
    auto run(std::string_view commands) -> std::string;

    /*-----------------------------------------------------------------------
     *  View
     *----------------------------------------------------------------------*/

    /** Turns the view about the screen's x, then y, then z axis. */
    void rotate(float degrees_x, float degrees_y, float degrees_z);

    /** Magnifies the view by @p factor (2 = twice as large); must be > 0. */
    void zoom(float factor);

    /** Slides the structure across the image by a number of pixels. */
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
     */
    [[nodiscard]] auto view() -> std::array<float, 13>;

    /** Restores a view that view() returned. */
    void set_view(const std::array<float, 13>& values);

    /** Renders the current view; the image is valid until the next call. */
    auto render(RenderQuality quality = RenderQuality::full) -> const Image&;

private:
    [[nodiscard]] auto mask_of(std::string_view expression) const -> AtomMask;
    void highlight(const std::string& selection_name);
    void rebuild_scene_if_stale();

    Structure structure_;
    Settings settings_;
    Display display_;
    NamedSelections named_;
    Scene scene_;
    Camera camera_;
    Renderer renderer_;
    int frame_ = 0;
    bool is_scene_stale_ = true;
    bool is_view_unset_ = true;
};

}  // namespace rna_render
