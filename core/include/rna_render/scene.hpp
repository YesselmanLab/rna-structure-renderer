#pragma once

/**
 * @file scene.hpp
 * @brief The shapes a structure becomes once its display is applied.
 *
 * A scene is independent of the camera: turning the view re-renders the same
 * scene, and only a change of structure, frame or display rebuilds it.
 */

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

#include "rna_render/display.hpp"
#include "rna_render/math.hpp"
#include "rna_render/settings.hpp"
#include "rna_render/structure.hpp"

namespace rna_render {

/**
 * A shape whose color has alpha below 255 is translucent: what lies behind
 * it shows through. Of several translucent shapes in front of each other
 * only the nearest is drawn. A click picks it like any other shape.
 *
 * Every shape carries a pick id in `atom`, which is what a click on the
 * image reports: an atom index (cartoon shapes give their residue's
 * backbone atom), -1 for nothing, or -2 - n for the n-th tagged shape an
 * application added.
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

/** A triangle, visible from both sides. */
struct Triangle {
    Vec3 a;
    Vec3 b;
    Vec3 c;
    Color color;
    int atom = -1;
    /**
     * Unit normals at a, b and c, for a curved surface made of triangles;
     * left zero, the triangle is flat.
     */
    std::array<Vec3, 3> normals{};
};

/** A set of shapes, in angstroms. */
struct Shapes {
    std::vector<Sphere> spheres;
    std::vector<Cylinder> cylinders;
    std::vector<Triangle> triangles;
};

/** Bits of Scene::atom_marks. */
constexpr std::uint8_t mark_selected = 1;
constexpr std::uint8_t mark_hovered = 2;

/** Everything to draw, with a sphere that bounds it. */
struct Scene : Shapes {
    Vec3 center;
    float radius = 1.0F;
    /**
     * Mark bits per atom, looked up through each shape's `atom` when the
     * image is drawn, so marking atoms needs no new scene. Empty = none.
     */
    std::vector<std::uint8_t> atom_marks;
};

/**
 * Turns the display of @p structure into shapes.
 *
 * @param structure Structure to draw, at its current frame.
 * @param display   The look of every atom; one entry per atom.
 * @param settings  Only `palette` is read.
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

/** Adds shapes to a scene; call fit_bounds() once all are in. */
void add_shapes(Scene& scene, const Shapes& shapes);

/** Sets the scene's center and radius to the sphere that bounds its shapes. */
void fit_bounds(Scene& scene);

/**
 * Reads shapes an application wants drawn (markers, axes, paths).
 *
 * @param json An object with any of these lists; `color` is a color name
 *             or "#rrggbb", `tag` (optional, >= 0) is what a click on the
 *             shape reports:
 *   "spheres":   [{"center": [x,y,z], "radius": 1.5, "color": "red", "tag": 0}]
 *   "cylinders": [{"start": [..], "end": [..], "radius": 0.3, "color": ".."}]
 *                (ends are rounded)
 *   "cones":     [{"base": [..], "tip": [..], "radius": 1, "color": ".."}]
 *   "triangles": [{"a": [..], "b": [..], "c": [..], "color": ".."}]
 *   "rings":     [{"center": [..], "axis": [..], "radius": 8,
 *                  "thickness": 0.3, "color": ".."}]
 *                (a torus; "degrees": 90 and "from": [..] make it an arc)
 * A color with alpha, "#rrggbbaa", makes a shape translucent.
 * @return The shapes, with each shape's `atom` holding its tag (-1 = none).
 * @throws std::invalid_argument on an unknown key or a bad value.
 */
[[nodiscard]] auto shapes_from_json(std::string_view json) -> Shapes;

}  // namespace rna_render
