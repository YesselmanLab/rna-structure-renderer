#pragma once

/**
 * @file scene.hpp
 * @brief The shapes a structure becomes once its display is applied.
 *
 * A scene is independent of the camera: turning the view re-renders the same
 * scene, and only a change of structure, frame or display rebuilds it.
 */

#include <vector>

#include "rna_render/display.hpp"
#include "rna_render/math.hpp"
#include "rna_render/settings.hpp"
#include "rna_render/structure.hpp"

namespace rna_render {

/**
 * Every shape records the atom it was drawn for (-1 = none), which is what
 * a click on the image selects. Cartoon shapes record their residue's
 * backbone atom.
 */
struct Sphere {
    Vec3 center;
    float radius = 0.0F;
    Color color;
    int atom = -1;
};

/** A cylinder with open ends; the builder closes them with spheres. */
struct Cylinder {
    Vec3 start;
    Vec3 end;
    float radius = 0.0F;
    Color color;
    int atom = -1;
};

/** A flat triangle, visible from both sides. */
struct Triangle {
    Vec3 a;
    Vec3 b;
    Vec3 c;
    Color color;
    int atom = -1;
};

/** Everything to draw, in angstroms, with a sphere that bounds it. */
struct Scene {
    std::vector<Sphere> spheres;
    std::vector<Cylinder> cylinders;
    std::vector<Triangle> triangles;
    Vec3 center;
    float radius = 1.0F;
};

/**
 * Turns the display of @p structure into shapes.
 *
 * @param structure Structure to draw, at its current frame.
 * @param display   The look of every atom; one entry per atom.
 * @param settings  Only `palette` and `selection_highlight` are read.
 * @return The scene; empty (radius 1) when nothing is shown.
 */
[[nodiscard]] auto build_scene(const Structure& structure,
                               const Display& display, const Settings& settings)
    -> Scene;

/**
 * Builds the scene the style rules of @p settings give, with no edits.
 *
 * @throws std::invalid_argument if a rule's `select` cannot be read.
 */
[[nodiscard]] auto build_scene(const Structure& structure,
                               const Settings& settings) -> Scene;

}  // namespace rna_render
