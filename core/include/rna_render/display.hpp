#pragma once

/**
 * @file display.hpp
 * @brief What each atom looks like right now: the state that commands such
 *        as show, hide, color and set edit.
 *
 * The style rules in the settings give the starting display; after that any
 * selection of atoms can be shown, hidden, recolored or resized on its own.
 */

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "rna_render/selection.hpp"
#include "rna_render/settings.hpp"
#include "rna_render/structure.hpp"

namespace rna_render {

/** Number of values of Representation; an atom has one look per value. */
constexpr std::size_t representation_count = 4;

/** How one atom is drawn, per representation (indexed by Representation). */
struct AtomLook {
    /** 0 = not drawn; otherwise 1 + the index of its Display::styles entry. */
    std::array<std::uint8_t, representation_count> style{};
    std::array<ColorScheme, representation_count> scheme{};
    /** The color used when the scheme is ColorScheme::uniform. */
    std::array<Color, representation_count> color{};
};

/** The look of every atom, and the sets of sizes and options they refer to. */
struct Display {
    /** Sizes and options; only `select` and the color fields are unused. */
    std::vector<Style> styles;
    std::vector<AtomLook> atoms;
    /** Atoms not drawn although they have a look; empty = none. */
    AtomMask hidden;
    /** Atoms marked with the selection highlight; empty = none. */
    AtomMask highlighted;
    /** Atoms marked as under the pointer; empty = none. */
    AtomMask hovered;
};

/**
 * Builds the starting display from the style rules of @p settings.
 *
 * Rules apply in order; a later rule replaces an earlier one for the same
 * atoms and representation.
 *
 * @throws std::invalid_argument if a rule's `select` cannot be read.
 */
[[nodiscard]] auto display_from_styles(const Structure& structure,
                                       const Settings& settings,
                                       const NamedSelections& named = {})
    -> Display;

/**
 * Gives atoms added after @p first_new_atom the looks the style rules of
 * @p settings give them, leaving the atoms before it as they are.
 *
 * @throws std::invalid_argument if a rule's `select` cannot be read.
 */
void extend_display(Display& display, const Structure& structure,
                    const Settings& settings, const NamedSelections& named);

/** Draws the atoms of @p mask in @p representation, keeping other looks. */
void show(Display& display, const AtomMask& mask,
          Representation representation);

/** Stops drawing the atoms of @p mask in one representation, or in all. */
void hide(Display& display, const AtomMask& mask,
          std::optional<Representation> representation);

/** Recolors the atoms of @p mask in every representation. */
void recolor(Display& display, const AtomMask& mask, ColorScheme scheme,
             Color uniform_color);

/**
 * Changes sizes or options for the atoms of @p mask only.
 *
 * @param style_json Style options to change, such as `{"stick_radius": 0.4}`.
 * @throws std::invalid_argument on an unknown option or bad value.
 */
void restyle(Display& display, const AtomMask& mask,
             std::string_view style_json);

}  // namespace rna_render
