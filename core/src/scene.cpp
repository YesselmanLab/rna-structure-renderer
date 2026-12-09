/**
 * @file scene.cpp
 * @brief Turns a structure and its style rules into spheres, cylinders and
 *        triangles.
 */

#include "rna_render/scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

#include "ribbon.hpp"

namespace rna_render {

namespace {

/*===========================================================================
 *  Colors
 *==========================================================================*/

/** Returns the color at @p fraction (clamped to 0..1) along evenly spaced
 * stops. */
auto gradient_color(const std::vector<Color>& stops, float fraction) -> Color {
    if (stops.empty()) return {};
    const float scaled =
        std::clamp(fraction, 0.0F, 1.0F) * static_cast<float>(stops.size() - 1);
    const std::size_t lower =
        std::min(static_cast<std::size_t>(scaled), stops.size() - 1);
    const std::size_t upper = std::min(lower + 1, stops.size() - 1);
    return mix(stops[lower], stops[upper], scaled - static_cast<float>(lower));
}

auto lookup(const std::map<std::string, Color>& colors, std::string_view key,
            Color fallback) -> Color {
    const auto found = colors.find(std::string(key));
    return found != colors.end() ? found->second : fallback;
}

/** Resolves the color scheme of one style rule for any atom. */
class Colorist {
public:
    Colorist(const Structure& structure, const Palette& palette)
        : structure_(structure),
          palette_(palette),
          chain_fraction_(fraction_along_chain(structure)) {}

    /**
     * Returns the color a scheme gives an atom.
     *
     * @param uniform_color The color ColorScheme::uniform draws.
     */
    [[nodiscard]] auto color(ColorScheme scheme, Color uniform_color,
                             int atom_index) const -> Color {
        const Atom& atom = structure_.atoms[atom_index];
        const Residue& residue = structure_.residues[atom.residue_index];
        switch (scheme) {
            case ColorScheme::uniform:
                return uniform_color;
            case ColorScheme::element:
                return lookup(palette_.element, element_symbol(atom.element),
                              palette_.element_default);
            case ColorScheme::nucleotide:
                return nucleotide_color(residue);
            case ColorScheme::chain:
                if (palette_.chain.empty()) return uniform_color;
                return palette_
                    .chain[static_cast<std::size_t>(residue.chain_index) %
                           palette_.chain.size()];
            case ColorScheme::position:
                return gradient_color(palette_.position_gradient,
                                      chain_fraction_[atom.residue_index]);
            case ColorScheme::value:
                return value_color(atom.residue_index);
        }
        return uniform_color;
    }

private:
    /** Each residue's place in its chain: 0 at the first, 1 at the last. */
    static auto fraction_along_chain(const Structure& structure)
        -> std::vector<float> {
        std::vector<int> chain_size(structure.chains.size(), 0);
        std::vector<float> fraction(structure.residues.size(), 0.0F);
        for (std::size_t i = 0; i < structure.residues.size(); ++i) {
            fraction[i] = static_cast<float>(
                chain_size[structure.residues[i].chain_index]++);
        }
        for (std::size_t i = 0; i < structure.residues.size(); ++i) {
            const int size = chain_size[structure.residues[i].chain_index];
            fraction[i] =
                size > 1 ? fraction[i] / static_cast<float>(size - 1) : 0.0F;
        }
        return fraction;
    }

    [[nodiscard]] auto nucleotide_color(const Residue& residue) const -> Color {
        char letter = nucleotide_letter(residue);
        if (letter == 'T') letter = 'U';
        return lookup(palette_.nucleotide, std::string_view(&letter, 1),
                      palette_.nucleotide_default);
    }

    [[nodiscard]] auto value_color(int residue_index) const -> Color {
        const std::vector<float>& values = structure_.residue_values;
        const bool has_value =
            static_cast<std::size_t>(residue_index) < values.size() &&
            !std::isnan(values[residue_index]);
        if (!has_value) return palette_.value_missing;
        const float span = palette_.value_max - palette_.value_min;
        const float fraction =
            span != 0.0F ? (values[residue_index] - palette_.value_min) / span
                         : 0.0F;
        return gradient_color(palette_.value_gradient, fraction);
    }

    const Structure& structure_;
    const Palette& palette_;
    std::vector<float> chain_fraction_;
};

/*===========================================================================
 *  Atoms and bonds
 *==========================================================================*/

/** The inputs every representation needs to draw the atoms of one style. */
struct StyleContext {
    const Structure& structure;
    const Display& display;
    const Style& style;
    const Colorist& colorist;
    const std::vector<char>& is_selected;  // atoms drawn with this style

    [[nodiscard]] auto color(int atom_index) const -> Color {
        const auto slot = static_cast<std::size_t>(style.representation);
        const AtomLook& look = display.atoms[atom_index];
        Color color =
            colorist.color(look.scheme[slot], look.color[slot], atom_index);
        const float solid = 1.0F - style.transparency;
        color.alpha = static_cast<std::uint8_t>(
            std::lround(static_cast<float>(color.alpha) * solid));
        return color;
    }
};

/** Adds a cylinder with a sphere on its end, so chained rods join smoothly. */
void add_rod(Scene& scene, const Cylinder& rod) {
    scene.cylinders.push_back(rod);
    scene.spheres.push_back({rod.end, rod.radius, rod.color, rod.atom});
}

void add_spheres(Scene& scene, const StyleContext& context, float radius_scale,
                 float min_radius) {
    const std::vector<Atom>& atoms = context.structure.atoms;
    for (int i = 0; i < static_cast<int>(atoms.size()); ++i) {
        if (context.is_selected[i] == 0) continue;
        const float radius = std::max(
            van_der_waals_radius(atoms[i].element) * radius_scale, min_radius);
        scene.spheres.push_back(
            {atoms[i].position, radius, context.color(i), i});
    }
}

/** Each bond is drawn as two half-sticks so each half takes its atom's color.
 */
void add_sticks(Scene& scene, const StyleContext& context) {
    const std::vector<Atom>& atoms = context.structure.atoms;
    for (const Bond& bond : context.structure.bonds) {
        if (context.is_selected[bond.first] == 0 ||
            context.is_selected[bond.second] == 0) {
            continue;
        }
        const Vec3 start = atoms[bond.first].position;
        const Vec3 end = atoms[bond.second].position;
        const Vec3 middle = (start + end) * 0.5F;
        const float radius = context.style.stick_radius;
        scene.cylinders.push_back(
            {start, middle, radius, context.color(bond.first), bond.first});
        scene.cylinders.push_back(
            {middle, end, radius, context.color(bond.second), bond.second});
    }
}

/*===========================================================================
 *  Cartoon: backbone tube
 *==========================================================================*/

// Consecutive residues are joined when the bond between them exists: closer
// than this, in angstroms (O3'-P is 1.6 A, C-N is 1.33 A).
constexpr float max_link_length = 2.5F;
// When a linking atom is missing from the file, fall back to the distance
// between trace atoms: P-P is at most ~7.5 A in RNA, CA-CA is 3.8 A.
constexpr float max_nucleic_trace_step = 8.5F;
constexpr float max_protein_trace_step = 4.6F;

/** One residue's point on the backbone curve. */
struct TracePoint {
    Vec3 position;
    int residue_index = 0;
    Color color;
    int atom = -1;  ///< the residue's backbone atom, which a click selects
};

/**
 * Returns the atom the tube passes through for a residue, or -1.
 *
 * A 5' terminal nucleotide often has no phosphate, so the tube falls back
 * to the next atoms along its backbone rather than leaving the residue out.
 */
auto trace_atom(const StyleContext& context, const Residue& residue) -> int {
    if (residue.kind == ResidueKind::protein) {
        return find_atom(context.structure, residue, "CA");
    }
    if (residue.kind != ResidueKind::nucleic) return -1;
    for (const std::string_view name :
         {std::string_view(context.style.nucleic_trace_atom),
          std::string_view("O5'"), std::string_view("C4'")}) {
        const int atom = find_atom(context.structure, residue, name);
        if (atom >= 0) return atom;
    }
    return -1;
}

auto continues_strand(const Structure& structure, const TracePoint& previous,
                      const TracePoint& next) -> bool {
    const Residue& a = structure.residues[previous.residue_index];
    const Residue& b = structure.residues[next.residue_index];
    if (a.chain_index != b.chain_index || a.kind != b.kind) return false;
    const bool is_nucleic = a.kind == ResidueKind::nucleic;
    const int link_start = find_atom(structure, a, is_nucleic ? "O3'" : "C");
    const int link_end = find_atom(structure, b, is_nucleic ? "P" : "N");
    if (link_start >= 0 && link_end >= 0) {
        return length(structure.atoms[link_end].position -
                      structure.atoms[link_start].position) <= max_link_length;
    }
    const float max_step =
        is_nucleic ? max_nucleic_trace_step : max_protein_trace_step;
    return length(next.position - previous.position) <= max_step;
}

/** Splits the selected polymer residues into unbroken strands. */
auto find_strands(const StyleContext& context)
    -> std::vector<std::vector<TracePoint>> {
    std::vector<std::vector<TracePoint>> strands;
    const Structure& structure = context.structure;
    for (int i = 0; i < static_cast<int>(structure.residues.size()); ++i) {
        const int atom = trace_atom(context, structure.residues[i]);
        if (atom < 0 || context.is_selected[atom] == 0) continue;
        const TracePoint point = {structure.atoms[atom].position, i,
                                  context.color(atom), atom};
        if (strands.empty() ||
            !continues_strand(structure, strands.back().back(), point)) {
            strands.emplace_back();
        }
        strands.back().push_back(point);
    }
    return strands;
}

/** Catmull-Rom spline: a smooth curve through p1..p2 shaped by p0 and p3. */
auto catmull_rom(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, float t) -> Vec3 {
    const float t2 = t * t;
    const float t3 = t2 * t;
    return (p1 * 2.0F + (p2 - p0) * t +
            (p0 * 2.0F - p1 * 5.0F + p2 * 4.0F - p3) * t2 +
            (p1 * 3.0F - p0 - p2 * 3.0F + p3) * t3) *
           0.5F;
}

void add_tube(Scene& scene, const std::vector<TracePoint>& strand,
              const Style& style) {
    const int last = static_cast<int>(strand.size()) - 1;
    const auto point_at = [&](int index) {
        return strand[std::clamp(index, 0, last)].position;
    };
    const int steps = std::max(style.tube_smoothness, 1);
    scene.spheres.push_back({strand.front().position, style.tube_radius,
                             strand.front().color, strand.front().atom});
    for (int i = 0; i < last; ++i) {
        Vec3 start = strand[i].position;
        for (int step = 1; step <= steps; ++step) {
            const float t =
                static_cast<float>(step) / static_cast<float>(steps);
            const Vec3 end = catmull_rom(point_at(i - 1), point_at(i),
                                         point_at(i + 1), point_at(i + 2), t);
            // Each half of the span belongs to the residue it is nearer.
            const TracePoint& owner =
                2 * step <= steps ? strand[i] : strand[i + 1];
            add_rod(scene,
                    {start, end, style.tube_radius, owner.color, owner.atom});
            start = end;
        }
    }
}

/*===========================================================================
 *  Cartoon: bases
 *==========================================================================*/

constexpr std::array<std::string_view, 6> six_ring = {"N1", "C2", "N3",
                                                      "C4", "C5", "C6"};
constexpr std::array<std::string_view, 5> five_ring = {"C4", "C5", "N7", "C8",
                                                       "N9"};

/** Fills a ring of a residue's base with triangles and rims it with rods. */
template <std::size_t Size>
void add_ring(Scene& scene, const StyleContext& context,
              const TracePoint& point,
              const std::array<std::string_view, Size>& names) {
    const Residue& residue = context.structure.residues[point.residue_index];
    std::array<Vec3, Size> corners;
    Vec3 middle;
    for (std::size_t i = 0; i < Size; ++i) {
        const int atom = find_atom(context.structure, residue, names[i]);
        if (atom < 0) return;  // incomplete base: draw nothing, not a guess
        corners[i] = context.structure.atoms[atom].position;
        middle = middle + corners[i] * (1.0F / static_cast<float>(Size));
    }
    for (std::size_t i = 0; i < Size; ++i) {
        const Vec3 next = corners[(i + 1) % Size];
        scene.triangles.push_back(
            {middle, corners[i], next, point.color, point.atom});
        add_rod(scene, {corners[i], next, context.style.base_radius,
                        point.color, point.atom});
    }
}

void add_base(Scene& scene, const StyleContext& context,
              const TracePoint& point) {
    const Residue& residue = context.structure.residues[point.residue_index];
    if (residue.kind != ResidueKind::nucleic) return;
    const bool is_purine = find_atom(context.structure, residue, "N9") >= 0;
    const bool is_slab = context.style.base_style == BaseStyle::slab;
    // A slab hangs from its glycosidic nitrogen; a ladder rung reaches the
    // atom on the Watson-Crick edge, where it meets its partner's rung.
    const std::string_view rod_end =
        is_slab ? (is_purine ? "N9" : "N1") : (is_purine ? "N1" : "N3");
    const int end_atom = find_atom(context.structure, residue, rod_end);
    if (end_atom < 0) return;
    add_rod(scene, {point.position, context.structure.atoms[end_atom].position,
                    context.style.base_radius, point.color, point.atom});
    if (!is_slab) return;
    add_ring(scene, context, point, six_ring);
    if (is_purine) add_ring(scene, context, point, five_ring);
}

/** Returns a protein strand as ribbon points: each with its C to O side. */
auto ribbon_points(const StyleContext& context,
                   const std::vector<TracePoint>& strand)
    -> std::vector<RibbonPoint> {
    std::vector<RibbonPoint> points;
    for (const TracePoint& point : strand) {
        const Residue& residue =
            context.structure.residues[point.residue_index];
        const int carbon = find_atom(context.structure, residue, "C");
        const int oxygen = find_atom(context.structure, residue, "O");
        Vec3 side;
        if (carbon >= 0 && oxygen >= 0) {
            side = normalized(context.structure.atoms[oxygen].position -
                              context.structure.atoms[carbon].position);
        }
        points.push_back({point.position, side, point.color, point.atom});
    }
    return points;
}

void add_cartoon(Scene& scene, const StyleContext& context) {
    const Style& style = context.style;
    std::vector<std::vector<RibbonPoint>> proteins;
    for (const std::vector<TracePoint>& strand : find_strands(context)) {
        const ResidueKind kind =
            context.structure.residues[strand.front().residue_index].kind;
        const bool is_ribbon =
            kind == ResidueKind::protein && style.ribbon_width > 0.0F;
        if (is_ribbon) {
            proteins.push_back(ribbon_points(context, strand));
            continue;
        }
        add_tube(scene, strand, style);
        if (style.base_style == BaseStyle::none) continue;
        for (const TracePoint& point : strand) add_base(scene, context, point);
    }
    // Strands pair across chains, so the folds are found for all at once.
    assign_folds(proteins);
    constexpr float loop_thinning = 0.45F;  // of the nucleic tube's radius
    const RibbonSizes sizes = {style.ribbon_width,
                               style.tube_radius * loop_thinning,
                               style.tube_smoothness};
    for (const std::vector<RibbonPoint>& chain : proteins) {
        add_ribbon(scene, chain, sizes);
    }
}

/*===========================================================================
 *  Whole scene
 *==========================================================================*/

void add_style(Scene& scene, const StyleContext& context) {
    const Style& style = context.style;
    switch (style.representation) {
        case Representation::spheres:
            add_spheres(scene, context, style.sphere_scale, 0.0F);
            break;
        case Representation::sticks:
            add_sticks(scene, context);
            add_spheres(scene, context, 0.0F, style.stick_radius);
            break;
        case Representation::ball_and_stick:
            add_sticks(scene, context);
            add_spheres(scene, context, style.ball_scale, style.stick_radius);
            break;
        case Representation::cartoon:
            add_cartoon(scene, context);
            break;
    }
}

/** Calls visit(point, reach) for every point that bounds a shape. */
template <class Visit>
void for_each_extent(const Shapes& shapes, Visit visit) {
    for (const Sphere& sphere : shapes.spheres) {
        visit(sphere.center, sphere.radius);
    }
    for (const Cylinder& cylinder : shapes.cylinders) {
        visit(cylinder.start, cylinder.radius);
        visit(cylinder.end, cylinder.radius);
    }
    for (const Triangle& triangle : shapes.triangles) {
        for (const Vec3 corner : {triangle.a, triangle.b, triangle.c}) {
            visit(corner, 0.0F);
        }
    }
}

}  // namespace

auto build_scene(const Structure& structure, const Display& display,
                 const Settings& settings) -> Scene {
    Scene scene;
    const Colorist colorist(structure, settings.palette);
    std::vector<char> uses_style(structure.atoms.size());
    for (std::size_t s = 0; s < display.styles.size(); ++s) {
        const Style& style = display.styles[s];
        const auto slot = static_cast<std::size_t>(style.representation);
        for (std::size_t i = 0; i < uses_style.size(); ++i) {
            const bool is_hidden =
                !display.hidden.empty() && display.hidden[i] != 0;
            const bool is_drawn =
                display.atoms[i].style[slot] == s + 1 && !is_hidden;
            uses_style[i] = is_drawn ? 1 : 0;
        }
        add_style(scene, {structure, display, style, colorist, uses_style});
    }
    fit_bounds(scene);
    return scene;
}

auto build_scene(const Structure& structure, const Settings& settings)
    -> Scene {
    return build_scene(structure, display_from_styles(structure, settings),
                       settings);
}

void fit_bounds(Scene& scene) {
    // Centered on the box around all shapes, just large enough to hold the
    // farthest one.
    constexpr float huge = 1e30F;
    Vec3 low = {huge, huge, huge};
    Vec3 high = {-huge, -huge, -huge};
    for_each_extent(scene, [&](Vec3 point, float /*reach*/) {
        low = {std::min(low.x, point.x), std::min(low.y, point.y),
               std::min(low.z, point.z)};
        high = {std::max(high.x, point.x), std::max(high.y, point.y),
                std::max(high.z, point.z)};
    });
    const bool is_empty = low.x > high.x;
    if (is_empty) return;
    scene.center = (low + high) * 0.5F;
    scene.radius = 0.0F;
    for_each_extent(scene, [&](Vec3 point, float reach) {
        scene.radius =
            std::max(scene.radius, length(point - scene.center) + reach);
    });
}

}  // namespace rna_render
