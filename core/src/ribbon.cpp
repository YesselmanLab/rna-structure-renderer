#include "ribbon.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace rna_render {

namespace {

constexpr float degrees_per_radian = 57.29578F;

/** The signed angle, in degrees, between the planes abc and bcd. */
auto dihedral(Vec3 a, Vec3 b, Vec3 c, Vec3 d) -> float {
    const Vec3 axis = normalized(c - b);
    const Vec3 first = cross(b - a, axis);
    const Vec3 second = cross(axis, d - c);
    return std::atan2(dot(cross(first, second), axis), dot(first, second)) *
           degrees_per_radian;
}

/**
 * Returns the fold four consecutive alpha carbons suggest for the middle
 * two: their twist and the distance from the first to the last tell a
 * helix (50 degrees, 5 A) from a strand (about 180 degrees, 10 A).
 */
auto fold_of_four(Vec3 a, Vec3 b, Vec3 c, Vec3 d) -> Fold {
    const float twist = dihedral(a, b, c, d);
    const float reach = length(d - a);
    // The alpha helix of Labesse et al. (P-SEA, 1997): twist 50 +- 20
    // degrees, 5.3 +- 0.5 A from the first to the fourth carbon, and
    // 5.5 +- 0.5 A between carbons two apart.
    const auto is_one_turn = [](Vec3 from, Vec3 to) {
        const float step = length(to - from);
        return step > 5.0F && step < 6.0F;
    };
    const bool is_helix = twist > 30.0F && twist < 70.0F && reach > 4.8F &&
                          reach < 5.8F && is_one_turn(a, c) &&
                          is_one_turn(b, d);
    if (is_helix) return Fold::helix;
    const bool is_strand = std::fabs(twist) > 120.0F && reach > 8.6F;
    return is_strand ? Fold::strand : Fold::loop;
}

/** Turns runs of @p fold shorter than @p shortest back into loop. */
void drop_short_runs(std::vector<RibbonPoint>& chain, Fold fold,
                     std::size_t shortest) {
    std::size_t start = 0;
    while (start < chain.size()) {
        std::size_t end = start;
        while (end < chain.size() && chain[end].fold == chain[start].fold) {
            ++end;
        }
        const bool is_too_short =
            chain[start].fold == fold && end - start < shortest;
        for (std::size_t i = start; is_too_short && i < end; ++i) {
            chain[i].fold = Fold::loop;
        }
        start = end;
    }
}

void assign_by_shape(std::vector<RibbonPoint>& chain) {
    for (RibbonPoint& point : chain) point.fold = Fold::loop;
    const auto fold_from = [&chain](std::size_t i) {
        return i + 3 < chain.size()
                   ? fold_of_four(chain[i].position, chain[i + 1].position,
                                  chain[i + 2].position, chain[i + 3].position)
                   : Fold::loop;
    };
    for (std::size_t i = 0; i + 3 < chain.size(); ++i) {
        const Fold fold = fold_from(i);
        if (fold == Fold::loop) continue;
        // One helical turn alone is a bend, not a helix: two in a row are
        // needed, and they claim their five residues. A strand claims only
        // the middle two, which it is sure of.
        const bool is_helix = fold == Fold::helix;
        if (is_helix && fold_from(i + 1) != Fold::helix) continue;
        const std::size_t first = is_helix ? i : i + 1;
        const std::size_t last = is_helix ? i + 4 : i + 2;
        for (std::size_t j = first; j <= last; ++j) {
            if (chain[j].fold != Fold::helix) chain[j].fold = fold;
        }
    }
}

/** A strand residue stays a strand only beside a strand of another run. */
void keep_paired_strands(std::vector<std::vector<RibbonPoint>>& chains) {
    constexpr float partner_distance = 5.6F;  // CA to CA across a sheet
    constexpr int nearest_partner = 3;        // residues apart in one chain
    struct Candidate {
        Vec3 position;
        std::size_t chain;
        int index;
        bool is_paired = false;
    };
    std::vector<Candidate> candidates;
    for (std::size_t c = 0; c < chains.size(); ++c) {
        for (std::size_t i = 0; i < chains[c].size(); ++i) {
            if (chains[c][i].fold != Fold::strand) continue;
            candidates.push_back(
                {chains[c][i].position, c, static_cast<int>(i)});
        }
    }
    for (std::size_t a = 0; a < candidates.size(); ++a) {
        for (std::size_t b = a + 1; b < candidates.size(); ++b) {
            const bool are_neighbors =
                candidates[a].chain == candidates[b].chain &&
                candidates[b].index - candidates[a].index < nearest_partner;
            if (are_neighbors) continue;
            if (length(candidates[a].position - candidates[b].position) >
                partner_distance) {
                continue;
            }
            candidates[a].is_paired = true;
            candidates[b].is_paired = true;
        }
    }
    for (const Candidate& candidate : candidates) {
        if (candidate.is_paired) continue;
        chains[candidate.chain][static_cast<std::size_t>(candidate.index)]
            .fold = Fold::loop;
    }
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

/** The backbone as the ribbon follows it: guide points and side vectors. */
struct Guide {
    std::vector<Vec3> positions;
    std::vector<Vec3> sides;
};

/**
 * Prepares a chain for drawing. A strand's alpha carbons zigzag and its
 * carbonyls point up and down in turn: the zigzag is averaged out and each
 * side vector is flipped to agree with the one before it.
 */
auto guide_of(const std::vector<RibbonPoint>& chain) -> Guide {
    const int last = static_cast<int>(chain.size()) - 1;
    const auto at = [&](int i) { return chain[std::clamp(i, 0, last)]; };
    Guide guide;
    for (int i = 0; i <= last; ++i) {
        const bool is_inside_strand = chain[i].fold == Fold::strand &&
                                      at(i - 1).fold == Fold::strand &&
                                      at(i + 1).fold == Fold::strand;
        guide.positions.push_back(is_inside_strand ? (at(i - 1).position +
                                                      chain[i].position * 2.0F +
                                                      at(i + 1).position) *
                                                         0.25F
                                                   : chain[i].position);
        Vec3 side = chain[i].side;
        if (length(side) <= 0.0F) {
            // No carbonyl in the file: the bend of the trace stands in.
            side = cross(chain[i].position - at(i - 1).position,
                         at(i + 1).position - chain[i].position);
        }
        const bool is_flipped = i > 0 && dot(side, guide.sides.back()) < 0.0F;
        guide.sides.push_back(normalized(is_flipped ? side * -1.0F : side));
    }
    return guide;
}

/** Half the ribbon's width at @p t along the span from residue i to i + 1. */
auto half_width_at(const std::vector<RibbonPoint>& chain, int i, float t,
                   float width) -> float {
    constexpr float arrow_head = 1.6F;  // times the strand's width
    const int last = static_cast<int>(chain.size()) - 1;
    const auto half_of = [&](int index) {
        return chain[std::clamp(index, 0, last)].fold == Fold::loop
                   ? 0.0F
                   : width * 0.5F;
    };
    const bool is_arrow = chain[i].fold == Fold::strand &&
                          chain[i + 1].fold == Fold::strand &&
                          (i + 2 > last || chain[i + 2].fold != Fold::strand);
    if (is_arrow) return width * 0.5F * arrow_head * (1.0F - t);
    return half_of(i) + (half_of(i + 1) - half_of(i)) * t;
}

/** A cross-section of the ribbon. */
struct Rung {
    Vec3 middle;
    Vec3 side;    ///< unit vector across the ribbon
    Vec3 normal;  ///< unit vector out of its face
    float half_width = 0.0F;
};

/** Adds the piece of ribbon between two rungs. */
void add_piece(Shapes& shapes, const Rung& from, const Rung& to,
               const RibbonPoint& owner, const RibbonSizes& sizes) {
    constexpr float edge_radius = 0.22F;
    constexpr float narrowest_ribbon = 0.05F;
    const bool is_tube = std::max(from.half_width, to.half_width) <
                         std::max(sizes.loop_radius, narrowest_ribbon);
    if (is_tube) {
        shapes.cylinders.push_back({from.middle, to.middle, sizes.loop_radius,
                                    owner.color, owner.atom});
        shapes.spheres.push_back(
            {to.middle, sizes.loop_radius, owner.color, owner.atom});
        return;
    }
    const std::array<Vec3, 4> corner = {
        from.middle - from.side * from.half_width,
        from.middle + from.side * from.half_width,
        to.middle - to.side * to.half_width,
        to.middle + to.side * to.half_width};
    Triangle first = {corner[0], corner[1], corner[2], owner.color, owner.atom};
    first.normals = {from.normal, from.normal, to.normal};
    Triangle second = {corner[1], corner[3], corner[2], owner.color,
                       owner.atom};
    second.normals = {from.normal, to.normal, to.normal};
    shapes.triangles.push_back(first);
    shapes.triangles.push_back(second);
    // Rounded edges give the flat band its thickness.
    for (const int edge : {0, 1}) {
        shapes.cylinders.push_back({corner[edge], corner[edge + 2], edge_radius,
                                    owner.color, owner.atom});
        shapes.spheres.push_back(
            {corner[edge + 2], edge_radius, owner.color, owner.atom});
    }
}

}  // namespace

void assign_folds(std::vector<std::vector<RibbonPoint>>& chains) {
    for (std::vector<RibbonPoint>& chain : chains) assign_by_shape(chain);
    keep_paired_strands(chains);
    for (std::vector<RibbonPoint>& chain : chains) {
        drop_short_runs(chain, Fold::strand, 3);
    }
}

void add_ribbon(Shapes& shapes, const std::vector<RibbonPoint>& chain,
                const RibbonSizes& sizes) {
    const Guide guide = guide_of(chain);
    const int last = static_cast<int>(chain.size()) - 1;
    const auto clamped = [last](int i) { return std::clamp(i, 0, last); };
    const int steps = std::max(sizes.smoothness, 1);
    const auto rung_at = [&](int i, int step) {
        const float t = static_cast<float>(step) / static_cast<float>(steps);
        const auto point = [&](float at) {
            return catmull_rom(guide.positions[clamped(i - 1)],
                               guide.positions[i],
                               guide.positions[clamped(i + 1)],
                               guide.positions[clamped(i + 2)], at);
        };
        constexpr float nudge = 0.01F;
        const Vec3 tangent = normalized(point(t + nudge) - point(t - nudge));
        Vec3 side =
            guide.sides[i] * (1.0F - t) + guide.sides[clamped(i + 1)] * t;
        side = normalized(side - tangent * dot(side, tangent));
        const float half_width =
            i < last ? half_width_at(chain, i, t, sizes.width) : 0.0F;
        return Rung{point(t), side, cross(tangent, side), half_width};
    };
    shapes.spheres.push_back({guide.positions.front(), sizes.loop_radius,
                              chain.front().color, chain.front().atom});
    for (int i = 0; i < last; ++i) {
        Rung from = rung_at(i, 0);
        for (int step = 1; step <= steps; ++step) {
            const Rung to = rung_at(i, step);
            // Each half of the span belongs to the residue it is nearer.
            const RibbonPoint& owner =
                2 * step <= steps ? chain[i] : chain[i + 1];
            add_piece(shapes, from, to, owner, sizes);
            from = to;
        }
    }
}

}  // namespace rna_render
