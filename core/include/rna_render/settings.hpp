#pragma once

/**
 * @file settings.hpp
 * @brief Every option of the renderer, and its JSON form.
 *
 * The same JSON document configures the C++, Python and JavaScript
 * interfaces. A key left out keeps its default; an unknown key is an error
 * that lists the valid ones. `settings_to_json(Settings{})` prints every
 * option with its default.
 */

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "rna_render/math.hpp"

namespace rna_render {

/**
 * An 8-bit color; alpha 0 is fully transparent. JSON form: "#rrggbb[aa]" or
 * a color name (see parse_color).
 */
struct Color {
    std::uint8_t red = 0;
    std::uint8_t green = 0;
    std::uint8_t blue = 0;
    std::uint8_t alpha = 255;
};

/** How a style rule draws the atoms it selects. */
enum class Representation { spheres, sticks, ball_and_stick, cartoon };

/** How a style rule colors the atoms it selects. */
enum class ColorScheme {
    uniform,     ///< the rule's own `color`
    element,     ///< palette.element
    nucleotide,  ///< palette.nucleotide (A, C, G, U; T as U)
    chain,       ///< palette.chain, cycling
    position,    ///< palette.position_gradient along each chain, 5' to 3'
    value,       ///< palette.value_gradient over Structure::residue_values
};

/** How the cartoon draws each base. */
enum class BaseStyle {
    none,
    ladder,  ///< one rod from the backbone to the base's pairing edge
    slab,    ///< filled ring(s) on a rod from the backbone
};

enum class Projection { perspective, orthographic };

/**
 * Where structures are drawn: `overlay` puts them all in one view, where
 * they are; `grid` gives each its own cell, fitted to it, all turned alike.
 */
enum class Layout { overlay, grid };

/** What a click, or the pointer resting on the image, takes hold of. */
enum class PickLevel { atom, residue, chain, object };

/** One style rule: which atoms, drawn how, colored how. Lengths in angstroms.
 */
struct Style {
    std::string select = "all";  ///< see selection.hpp for the language
    Representation representation = Representation::cartoon;
    ColorScheme color_scheme = ColorScheme::nucleotide;
    Color color = {128, 128, 128, 255};  ///< used by ColorScheme::uniform
    float sphere_scale =
        1.0F;  ///< spheres: multiple of the van der Waals radius
    float ball_scale = 0.25F;  ///< ball_and_stick: same, for the balls
    float stick_radius = 0.2F;
    float tube_radius = 0.7F;  ///< cartoon backbone
    int tube_smoothness = 6;   ///< cartoon: curve segments per residue
    BaseStyle base_style = BaseStyle::slab;
    float base_radius = 0.3F;  ///< cartoon: rod and base-edge thickness
    std::string nucleic_trace_atom = "P";  ///< cartoon: atom the tube follows
    /** cartoon: width of protein helices and strands; 0 draws a tube. */
    float ribbon_width = 2.8F;
    /** 0 = solid, 1 = invisible; what lies behind shows through. */
    float transparency = 0.0F;
};

/** Colors each scheme draws from. */
struct Palette {
    std::map<std::string, Color> element;  ///< by upper-case symbol
    Color element_default = {255, 20, 147, 255};
    std::map<std::string, Color> nucleotide;  ///< keys A, C, G, U
    Color nucleotide_default = {160, 160, 160, 255};
    std::vector<Color> chain;
    std::vector<Color> position_gradient;
    std::vector<Color> value_gradient;
    float value_min = 0.0F;  ///< value drawn with the gradient's first color
    float value_max = 1.0F;  ///< value drawn with the gradient's last color
    Color value_missing = {200, 200, 200, 255};  ///< residues with NaN

    Palette();  ///< fills in the default colors
};

/** Blinn-Phong shading with one directional light. Weights are 0 to 1. */
struct Lighting {
    Vec3 direction = {-0.3F, 0.4F, 1.0F};  ///< toward the light; +z = viewer
    float ambient = 0.45F;
    float diffuse = 0.6F;
    float specular = 0.15F;
    float shininess = 40.0F;
};

/** Dark lines where depth jumps, as in an illustration. */
struct Outline {
    float width_pixels = 1.5F;  ///< 0 turns outlines off
    Color color = {0, 0, 0, 255};
    float depth_step = 1.5F;  ///< angstroms of depth jump that draw a line
};

/** Darkens crevices: a pixel deeper than its surroundings gets less light. */
struct AmbientOcclusion {
    float strength = 0.5F;  ///< 0 turns it off
    float radius = 5.0F;    ///< angstroms over which surroundings are averaged
};

/** How a group of atoms is marked: a ring around them and a tint on them. */
struct Highlight {
    Color color = {255, 0, 255, 255};
    /** How far the atoms' own color moves to `color`: 0 = not at all. */
    float strength = 0.3F;
    /** Width of the ring of `color` drawn around the atoms; 0 = no ring. */
    float halo_pixels = 3.0F;
};

/** Everything that decides what an image looks like. */
struct Settings {
    int width = 1200;                         ///< pixels
    int height = 900;                         ///< pixels
    Color background = {255, 255, 255, 255};  ///< "#00000000" = transparent
    int supersample =
        2;  ///< samples per pixel edge; 1 = fastest, 3 = smoothest
    Projection projection = Projection::perspective;
    float field_of_view_degrees = 20.0F;  ///< perspective only
    float fog = 0.25F;  ///< 0 to 1: how far the back fades into the background
    Lighting lighting;
    Outline outline;
    AmbientOcclusion ambient_occlusion;
    Highlight selection_highlight;
    /** The mark on what the pointer is over. */
    Highlight hover_highlight = {{0, 170, 255, 255}, 0.25F, 2.5F};
    PickLevel pick_level = PickLevel::residue;
    Layout layout = Layout::overlay;
    Palette palette;
    std::vector<Style> styles;  ///< applied in order; each adds what it draws

    Settings();  ///< fills in the default style rules
};

/**
 * Reads settings from JSON, starting from the defaults.
 *
 * @param json A JSON object; any subset of the keys settings_to_json prints.
 *             A `styles` or gradient array replaces the default one whole.
 * @return The settings.
 * @throws std::invalid_argument on malformed JSON, an unknown key (the
 *         message lists the valid keys), or a value of the wrong kind.
 */
[[nodiscard]] auto settings_from_json(std::string_view json) -> Settings;

/**
 * Checks that every number of @p settings is in the range the renderer can
 * draw: image sides 1 to 16384, supersample 1 to 4, sizes not negative and
 * not absurd. The functions that read JSON call it; call it after changing
 * a Settings by hand.
 *
 * @throws std::invalid_argument naming the setting and its range.
 */
void check_settings(const Settings& settings);

/**
 * Changes the settings that @p json names and leaves the rest as they are.
 *
 * @throws std::invalid_argument as settings_from_json does; @p settings is
 *         then unchanged.
 */
void update_settings_from_json(Settings& settings, std::string_view json);

/**
 * Changes the options of one style rule that @p json names, for example
 * `{"stick_radius": 0.4}`.
 *
 * @throws std::invalid_argument on an unknown key or bad value; @p style is
 *         then unchanged.
 */
void update_style_from_json(Style& style, std::string_view json);

/** Returns the color @p fraction of the way from @p from to @p to. */
[[nodiscard]] auto mix(Color from, Color to, float fraction) -> Color;

/**
 * Returns the style options that can be set for a selection of atoms:
 * the sizes and drawing options of Style (stick_radius, tube_radius, ...).
 */
[[nodiscard]] auto style_size_options() -> std::vector<std::string>;

/**
 * Reads a color.
 *
 * @param text "#rrggbb", "#rrggbbaa", or a name such as "red" or "slate".
 * @throws std::invalid_argument if @p text is neither.
 */
[[nodiscard]] auto parse_color(std::string_view text) -> Color;

/** Returns @p settings as indented JSON that settings_from_json reads back. */
[[nodiscard]] auto settings_to_json(const Settings& settings) -> std::string;

}  // namespace rna_render
