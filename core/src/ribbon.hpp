#pragma once

/**
 * @file ribbon.hpp
 * @brief Protein cartoons: flat ribbons for helices and strands, a thin
 *        tube for the loops between them.
 *
 * Private to the core; scene.cpp gives it the backbone of each chain.
 */

#include <vector>

#include "rna_render/math.hpp"
#include "rna_render/scene.hpp"

namespace rna_render {

/** What a protein residue is part of. */
enum class Fold { loop, helix, strand };

/** One residue of a protein backbone. */
struct RibbonPoint {
    Vec3 position;  ///< its alpha carbon
    /** Unit vector across the ribbon (C to O); zero when the file lacks O. */
    Vec3 side;
    Color color;
    int atom = -1;  ///< what a click on its part of the ribbon picks
    Fold fold = Fold::loop;
};

/** The sizes of a ribbon, in angstroms. */
struct RibbonSizes {
    float width = 2.8F;        ///< of helices and strands
    float loop_radius = 0.3F;  ///< of the tube between them
    int smoothness = 6;        ///< curve segments per residue
};

/**
 * Says which residues of each chain are helix or strand, from the shape of
 * the alpha-carbon trace alone, so it works for any file: a helix turns by
 * about 50 degrees per residue and rises 1.5 A; a strand is stretched out
 * and lies beside another strand.
 *
 * @param chains Unbroken backbones; `fold` is set on every point.
 */
void assign_folds(std::vector<std::vector<RibbonPoint>>& chains);

/** Adds the ribbon of one unbroken backbone, folds already assigned. */
void add_ribbon(Shapes& shapes, const std::vector<RibbonPoint>& chain,
                const RibbonSizes& sizes);

}  // namespace rna_render
