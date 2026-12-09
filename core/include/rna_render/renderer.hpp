#pragma once

/**
 * @file renderer.hpp
 * @brief Draws a scene into an RGBA image on the CPU.
 *
 * Every sphere and cylinder is ray-cast exactly per pixel (no triangle
 * meshes), into a depth buffer; lighting, ambient occlusion, fog and
 * outlines are then computed once per pixel from that buffer.
 */

#include <cstdint>
#include <vector>

#include "rna_render/math.hpp"
#include "rna_render/scene.hpp"
#include "rna_render/settings.hpp"

namespace rna_render {

/** Where the scene is seen from. The viewer looks down -z after rotation. */
struct Camera {
    Mat3 rotation;             ///< structure coordinates -> view coordinates
    Vec3 center;               ///< structure point at the middle of the image
    float view_radius = 1.0F;  ///< angstroms from the middle to the short edge
};

/**
 * The range of Camera::view_radius, in angstroms: an atom fills the image
 * at the one end and a ribosome is a dot at the other. The renderer draws a
 * radius outside it as the nearest end.
 */
constexpr float min_view_radius = 0.01F;
constexpr float max_view_radius = 1e6F;

/** Returns a camera that shows the whole scene, unrotated. */
[[nodiscard]] auto fit_camera(const Scene& scene) -> Camera;

/** An image, row by row from the top, four bytes (R, G, B, A) per pixel. */
struct Image {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
};

/** A pixel of the image: column from the left edge, row from the top. */
struct Pixel {
    int column = 0;
    int row = 0;
};

/** Where a scene point lands on the image, in pixels from its top left. */
struct ImagePoint {
    float column = 0.0F;
    float row = 0.0F;
    float depth = 0.0F;  ///< view z in angstroms; larger is nearer
};

/**
 * Projects a scene point onto the image, for placing labels and overlays.
 * The point may land outside the image.
 */
[[nodiscard]] auto project(const Camera& camera, const Settings& settings,
                           Vec3 point) -> ImagePoint;

/**
 * The reverse of project(): the scene point drawn at @p point. Take the
 * depth from project() of something that should stay under the pointer,
 * such as the object being dragged.
 */
[[nodiscard]] auto unproject(const Camera& camera, const Settings& settings,
                             ImagePoint point) -> Vec3;

/** Renders scenes, reusing its buffers from one frame to the next. */
class Renderer {
public:
    /** A surface's color and the marks of the atom it was drawn for. */
    struct Paint {
        std::uint8_t red;
        std::uint8_t green;
        std::uint8_t blue;
        std::uint8_t mark;  ///< Scene::atom_marks bits
    };

    /** One supersample: nearest surface seen through it. */
    struct Sample {
        float depth;     ///< view z in angstroms; larger is nearer
        float normal_x;  ///< view-space surface normal; z is implied (>= 0)
        float normal_y;
        Paint paint;
    };

    /**
     * Renders @p scene.
     *
     * @param scene    Shapes to draw.
     * @param camera   Viewpoint.
     * @param settings Image size, lighting and effects.
     * @return The image, valid until the next call.
     * @throws std::invalid_argument if width or height is outside 1..16384
     *         or supersample is outside 1..4.
     */
    auto render(const Scene& scene, const Camera& camera,
                const Settings& settings) -> const Image&;

    /**
     * Frees the working memory kept between frames (about 40 bytes per
     * sample; 170 MB at 1200 x 900, supersample 2). The last image stays
     * valid and the next render() takes the memory again. For a page or a
     * program that holds many viewers and draws few of them at a time.
     */
    void release_buffers();

    /**
     * Finds what was drawn at a pixel.
     *
     * @return The pick id of the nearest shape at @p pixel (Sphere::atom), or
     * -1 for background, a shape with no atom, or a pixel off the image.
     */
    [[nodiscard]] auto pick(const Scene& scene, const Camera& camera,
                            const Settings& settings, Pixel pixel) -> int;

private:
    std::vector<Sample> samples_;
    std::vector<Sample> ghosts_;  // the nearest translucent surface per sample
    std::vector<float> depth_;    // sample depths with the background filled in
    std::vector<float> blurred_;  // depth_, averaged over the occlusion radius
    std::vector<float> nearest_;  // depth_, max over the outline width
    std::vector<float> scratch_;
    std::vector<std::uint8_t> halo_;  // mark bits of the rings around marks
    std::vector<std::uint8_t> halo_scratch_;
    std::vector<Color> shaded_;
    Image image_;
};

}  // namespace rna_render
