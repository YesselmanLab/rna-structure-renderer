/**
 * @file display.cpp
 * @brief Editing the per-atom display state.
 */

#include "rna_render/display.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace rna_render {

namespace {

auto index_of(Representation representation) -> std::size_t {
    return static_cast<std::size_t>(representation);
}

/** Drops the styles no atom refers to, renumbering the atoms' references. */
void drop_unused_styles(Display& display) {
    std::vector<std::uint8_t> new_number(display.styles.size() + 1, 0);
    for (const AtomLook& look : display.atoms) {
        for (const std::uint8_t number : look.style) new_number[number] = 1;
    }
    std::vector<Style> kept;
    for (std::size_t number = 1; number < new_number.size(); ++number) {
        if (new_number[number] == 0) continue;
        kept.push_back(std::move(display.styles[number - 1]));
        new_number[number] = static_cast<std::uint8_t>(kept.size());
    }
    new_number[0] = 0;
    for (AtomLook& look : display.atoms) {
        for (std::uint8_t& number : look.style) number = new_number[number];
    }
    display.styles = std::move(kept);
}

/**
 * Appends a style and returns the number atoms refer to it by.
 *
 * Callers that edit a display call drop_unused_styles() first, so the limit
 * counts only styles still in use.
 */
auto add_style(Display& display, Style style) -> std::uint8_t {
    constexpr std::size_t max_styles = std::numeric_limits<std::uint8_t>::max();
    if (display.styles.size() == max_styles) {
        throw std::invalid_argument(
            "more than 255 differently sized groups of atoms are in use");
    }
    display.styles.push_back(std::move(style));
    return static_cast<std::uint8_t>(display.styles.size());
}

/** Returns the number of the first style of a representation, adding one if
 * needed. */
auto style_for(Display& display, Representation representation)
    -> std::uint8_t {
    for (std::size_t i = 0; i < display.styles.size(); ++i) {
        if (display.styles[i].representation == representation) {
            return static_cast<std::uint8_t>(i + 1);
        }
    }
    Style style;
    style.representation = representation;
    // Atoms are easiest to read by element; a cartoon has no atoms to show.
    style.color_scheme = representation == Representation::cartoon
                             ? ColorScheme::nucleotide
                             : ColorScheme::element;
    return add_style(display, std::move(style));
}

/** Reports whether any atom outside @p mask uses style @p number. */
auto is_shared_beyond(const Display& display, const AtomMask& mask,
                      std::uint8_t number) -> bool {
    for (std::size_t i = 0; i < display.atoms.size(); ++i) {
        if (mask[i] != 0) continue;
        const auto& styles = display.atoms[i].style;
        if (std::find(styles.begin(), styles.end(), number) != styles.end()) {
            return true;
        }
    }
    return false;
}

/**
 * Returns the style number that replaces @p number for the selection, with
 * the options of @p style_json applied.
 *
 * The style is changed in place when only the selection uses it, and copied
 * first when other atoms share it.
 */
auto restyled(Display& display, const AtomMask& mask, std::uint8_t number,
              std::string_view style_json) -> std::uint8_t {
    Style changed = display.styles[number - 1];
    update_style_from_json(changed, style_json);
    if (is_shared_beyond(display, mask, number)) {
        return add_style(display, std::move(changed));
    }
    display.styles[number - 1] = std::move(changed);
    return number;
}

}  // namespace

auto display_from_styles(const Structure& structure, const Settings& settings,
                         const NamedSelections& named) -> Display {
    Display display;
    display.atoms.resize(structure.atoms.size());
    for (const Style& style : settings.styles) {
        const AtomMask mask = Selection(style.select).select(structure, named);
        const std::uint8_t number = add_style(display, style);
        const std::size_t slot = index_of(style.representation);
        for (std::size_t i = 0; i < mask.size(); ++i) {
            if (mask[i] == 0) continue;
            display.atoms[i].style[slot] = number;
            display.atoms[i].scheme[slot] = style.color_scheme;
            display.atoms[i].color[slot] = style.color;
        }
    }
    return display;
}

void extend_display(Display& display, const Structure& structure,
                    const Settings& settings, const NamedSelections& named) {
    drop_unused_styles(display);
    Display fresh = display_from_styles(structure, settings, named);
    const auto offset = static_cast<std::uint8_t>(display.styles.size());
    constexpr std::size_t max_styles = std::numeric_limits<std::uint8_t>::max();
    if (display.styles.size() + fresh.styles.size() > max_styles) {
        throw std::invalid_argument(
            "more than 255 differently sized groups of atoms are in use");
    }
    for (Style& style : fresh.styles)
        display.styles.push_back(std::move(style));
    for (std::size_t i = display.atoms.size(); i < fresh.atoms.size(); ++i) {
        AtomLook look = fresh.atoms[i];
        for (std::uint8_t& number : look.style) {
            if (number != 0)
                number = static_cast<std::uint8_t>(number + offset);
        }
        display.atoms.push_back(look);
    }
    // Masks that exist cover every atom; the new atoms start unmarked.
    for (AtomMask* mask :
         {&display.hidden, &display.highlighted, &display.hovered}) {
        if (!mask->empty()) mask->resize(display.atoms.size(), 0);
    }
}

void show(Display& display, const AtomMask& mask,
          Representation representation) {
    drop_unused_styles(display);
    const std::uint8_t number = style_for(display, representation);
    const Style& style = display.styles[number - 1];
    const std::size_t slot = index_of(representation);
    for (std::size_t i = 0; i < mask.size(); ++i) {
        AtomLook& look = display.atoms[i];
        const bool is_newly_shown = mask[i] != 0 && look.style[slot] == 0;
        if (!is_newly_shown) continue;
        look.style[slot] = number;
        look.scheme[slot] = style.color_scheme;
        look.color[slot] = style.color;
    }
}

void hide(Display& display, const AtomMask& mask,
          std::optional<Representation> representation) {
    for (std::size_t i = 0; i < mask.size(); ++i) {
        if (mask[i] == 0) continue;
        if (representation.has_value()) {
            display.atoms[i].style[index_of(*representation)] = 0;
        } else {
            display.atoms[i].style.fill(0);
        }
    }
}

void recolor(Display& display, const AtomMask& mask, ColorScheme scheme,
             Color uniform_color) {
    for (std::size_t i = 0; i < mask.size(); ++i) {
        if (mask[i] == 0) continue;
        display.atoms[i].scheme.fill(scheme);
        display.atoms[i].color.fill(uniform_color);
    }
}

void restyle(Display& display, const AtomMask& mask,
             std::string_view style_json) {
    drop_unused_styles(display);
    // Old style number -> the number that replaces it for the selection.
    std::vector<std::uint8_t> replacement(display.styles.size() + 1, 0);
    for (std::size_t i = 0; i < mask.size(); ++i) {
        if (mask[i] == 0) continue;
        for (std::uint8_t& number : display.atoms[i].style) {
            const bool is_first_use = number != 0 && replacement[number] == 0;
            if (is_first_use) {
                replacement[number] =
                    restyled(display, mask, number, style_json);
            }
            number = replacement[number];
        }
    }
}

}  // namespace rna_render
