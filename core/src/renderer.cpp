/**
 * @file renderer.cpp
 * @brief Ray-casts spheres, cylinders and triangles, then shades the result.
 */

#include "rna_render/renderer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <thread>
#include <utility>

namespace rna_render {

namespace {

/** Reports whether what lies behind a shape of this color shows through. */
auto is_translucent(Color color) -> bool {
    constexpr std::uint8_t solid = 255;
    return color.alpha != solid;
}

/**
 * Converts a sample coordinate to an int. A shape very near the eye or very
 * large lands far outside the image, where a plain cast is undefined; here
 * it lands on a far-away sample instead, and nan before every sample.
 */
auto to_sample(float coordinate) -> int {
    constexpr float farthest = 1e9F;
    if (!(coordinate > -farthest)) return static_cast<int>(-farthest);
    return static_cast<int>(std::min(coordinate, farthest));
}

using Paint = Renderer::Paint;
using Sample = Renderer::Sample;

constexpr float empty_depth = -1e30F;
// Shapes closer to the eye than this fraction of the eye distance are
// skipped, which keeps the perspective scale finite.
constexpr float near_clip_fraction = 0.05F;

/*===========================================================================
 *  Row bands: every pass works on rows, so each is split across threads
 *==========================================================================*/

/** Rows [first, end) of the sample grid or of the image. */
struct RowBand {
    int first;
    int end;
};

/**
 * Calls work(RowBand) for bands that together cover rows [0, row_count).
 *
 * Bands run on separate threads, so @p work must only write to its own rows.
 * WebAssembly builds run the single band in place.
 */
template <class Work>
void for_row_bands(int row_count, Work work) {
#ifdef __EMSCRIPTEN__
    const int band_count = 1;
#else
    // More threads than this stop paying off: the passes are memory-bound.
    constexpr unsigned max_threads = 8;
    // Below this many rows per thread, starting it costs more than it saves.
    constexpr int min_rows_per_thread = 64;
    const int band_count = std::clamp(
        row_count / min_rows_per_thread, 1,
        static_cast<int>(std::min(
            std::max(std::thread::hardware_concurrency(), 1U), max_threads)));
#endif
    if (band_count == 1) {
        work(RowBand{0, row_count});
        return;
    }
    std::vector<std::thread> threads;
    for (int i = 0; i < band_count; ++i) {
        const RowBand band = {row_count * i / band_count,
                              row_count * (i + 1) / band_count};
        threads.emplace_back([band, &work] { work(band); });
    }
    for (std::thread& thread : threads) thread.join();
}

/*===========================================================================
 *  Rasterizing: scene -> nearest surface per sample
 *==========================================================================*/

/**
 * Maps scene coordinates to a grid of samples over the image.
 *
 * Perspective is applied per shape: each shape is drawn orthographically at
 * the magnification of its own depth. For the narrow fields of view used on
 * molecules this is indistinguishable from true perspective, and it keeps
 * spheres circular so they can be ray-cast in closed form.
 */
class Projector {
public:
    /** @param samples_per_pixel Grid samples along one edge of a pixel. */
    Projector(const Camera& camera, const Settings& settings,
              int samples_per_pixel)
        : camera_(camera),
          width_(settings.width * samples_per_pixel),
          height_(settings.height * samples_per_pixel),
          is_perspective_(settings.projection == Projection::perspective) {
        const float view_radius =
            std::clamp(camera.view_radius, min_view_radius, max_view_radius);
        samples_per_angstrom_ = static_cast<float>(std::min(width_, height_)) /
                                (2.0F * view_radius);
        const float half_angle =
            settings.field_of_view_degrees * 3.14159265F / 360.0F;
        eye_distance_ = view_radius / std::tan(half_angle);
    }

    [[nodiscard]] auto width() const -> int { return width_; }
    [[nodiscard]] auto height() const -> int { return height_; }
    [[nodiscard]] auto samples_per_angstrom() const -> float {
        return samples_per_angstrom_;
    }
    [[nodiscard]] auto to_view(Vec3 point) const -> Vec3 {
        return camera_.rotation * (point - camera_.center);
    }
    /** Turns a direction of the scene into the view. */
    [[nodiscard]] auto turned(Vec3 direction) const -> Vec3 {
        return camera_.rotation * direction;
    }
    [[nodiscard]] auto is_too_near(float z) const -> bool {
        return is_perspective_ &&
               eye_distance_ - z < near_clip_fraction * eye_distance_;
    }
    [[nodiscard]] auto scale_at(float z) const -> float {
        if (!is_perspective_) return samples_per_angstrom_;
        return samples_per_angstrom_ * eye_distance_ / (eye_distance_ - z);
    }
    [[nodiscard]] auto column_of(float view_x, float scale) const -> float {
        return static_cast<float>(width_) * 0.5F + view_x * scale;
    }
    [[nodiscard]] auto row_of(float view_y, float scale) const -> float {
        return static_cast<float>(height_) * 0.5F - view_y * scale;
    }

private:
    const Camera& camera_;
    int width_;
    int height_;
    float samples_per_angstrom_;
    bool is_perspective_;
    float eye_distance_ = 1.0F;
};

/** Ray-casts shapes into the sample grid: the nearest surface per sample. */
class SampleGrid {
public:
    SampleGrid(std::vector<Sample>& samples, const Camera& camera,
               const Settings& settings)
        : view_(camera, settings, settings.supersample),
          width_(view_.width()),
          height_(view_.height()),
          samples_(samples) {
        samples_.resize(static_cast<std::size_t>(width_) * height_);
        band_ = {0, height_};
    }

    [[nodiscard]] auto width() const -> int { return width_; }
    [[nodiscard]] auto height() const -> int { return height_; }
    [[nodiscard]] auto samples_per_angstrom() const -> float {
        return view_.samples_per_angstrom();
    }

    /** A grid like @p other that draws into @p samples. */
    SampleGrid(std::vector<Sample>& samples, const SampleGrid& other)
        : view_(other.view_),
          width_(other.width_),
          height_(other.height_),
          samples_(samples),
          band_(other.band_) {
        samples_.resize(static_cast<std::size_t>(width_) * height_);
    }

    /** Returns a copy that clears and draws only the rows of @p band. */
    [[nodiscard]] auto clipped_to(RowBand band) const -> SampleGrid {
        SampleGrid clipped = *this;
        clipped.band_ = band;
        return clipped;
    }

    /** Empties this grid's band and draws the whole scene into it. */
    void draw(const Scene& scene) {
        marks_ = &scene.atom_marks;
        std::fill(
            samples_.begin() +
                static_cast<std::ptrdiff_t>(band_.first) * width_,
            samples_.begin() + static_cast<std::ptrdiff_t>(band_.end) * width_,
            Sample{empty_depth, 0.0F, 0.0F, {}});
        const auto draw_layer = [this](const auto& shapes) {
            for (const auto& shape : shapes) {
                if (is_translucent(shape.color) == holds_translucent_) {
                    draw(shape);
                }
            }
        };
        draw_layer(scene.spheres);
        draw_layer(scene.cylinders);
        draw_layer(scene.triangles);
    }

    /**
     * Returns a copy that draws the translucent shapes instead of the solid
     * ones into @p samples; each sample's `paint.mark` then holds the
     * shape's alpha, not its mark bits.
     */
    [[nodiscard]] auto for_translucent(std::vector<Sample>& samples) const
        -> SampleGrid {
        SampleGrid grid(samples, *this);
        grid.holds_translucent_ = true;
        return grid;
    }

    /**
     * Returns the pick id of the nearest shape at one sample of this grid's
     * band, which must be a single row; -1 when nothing is there.
     */
    [[nodiscard]] auto atom_at(const Scene& scene, int sample_column) -> int {
        Sample& target =
            samples_[static_cast<std::size_t>(band_.first) * width_ +
                     sample_column];
        target.depth = empty_depth;
        int atom = -1;
        // Drawing a shape moves the sample's depth only when it is nearest so
        // far.
        const auto draw_and_track = [&](const auto& shapes) {
            for (const auto& shape : shapes) {
                const float depth_before = target.depth;
                draw(shape);
                if (target.depth != depth_before) atom = shape.atom;
            }
        };
        draw_and_track(scene.spheres);
        draw_and_track(scene.cylinders);
        draw_and_track(scene.triangles);
        return atom;
    }

private:
    [[nodiscard]] auto paint_of(Color color, int atom) const -> Paint {
        const bool has_mark = marks_ != nullptr && atom >= 0 &&
                              static_cast<std::size_t>(atom) < marks_->size();
        const std::uint8_t mark = has_mark ? (*marks_)[atom] : std::uint8_t{0};
        return {color.red, color.green, color.blue,
                holds_translucent_ ? color.alpha : mark};
    }

    void draw(const Sphere& sphere) {
        const Vec3 center = view_.to_view(sphere.center);
        if (view_.is_too_near(center.z)) return;
        const Paint paint = paint_of(sphere.color, sphere.atom);
        const float scale = view_.scale_at(center.z);
        const float radius = sphere.radius * scale;
        const float x = view_.column_of(center.x, scale);
        const float y = view_.row_of(center.y, scale);
        const int last_row = std::min(band_.end - 1, to_sample(y + radius));
        for (int row = std::max(band_.first, to_sample(y - radius));
             row <= last_row; ++row) {
            const float dy = static_cast<float>(row) + 0.5F - y;
            const float half_chord_squared = radius * radius - dy * dy;
            if (half_chord_squared <= 0.0F) continue;
            const float half_chord = std::sqrt(half_chord_squared);
            const int first =
                std::max(0, to_sample(std::ceil(x - half_chord - 0.5F)));
            const int last = std::min(
                width_ - 1, to_sample(std::floor(x + half_chord - 0.5F)));
            Sample* sample =
                &samples_[static_cast<std::size_t>(row) * width_ + first];
            for (int column = first; column <= last; ++column, ++sample) {
                const float dx = static_cast<float>(column) + 0.5F - x;
                const float dz =
                    std::sqrt(std::max(half_chord_squared - dx * dx, 0.0F));
                const float depth = center.z + dz / scale;
                if (depth > sample->depth) {
                    *sample = {depth, dx / radius, -dy / radius, paint};
                }
            }
        }
    }

    /**
     * Ray-casts the side of a cylinder; a viewing ray is x, y = const.
     *
     * Works in sample units with z measured from the start point, so the
     * quadratic's terms stay small enough for single precision.
     */
    void draw(const Cylinder& cylinder) {
        const Vec3 start = view_.to_view(cylinder.start);
        const Vec3 end = view_.to_view(cylinder.end);
        if (view_.is_too_near(start.z) || view_.is_too_near(end.z)) return;
        const float scale = view_.scale_at((start.z + end.z) * 0.5F);
        const float radius = cylinder.radius * scale;
        const float start_x = view_.column_of(start.x, view_.scale_at(start.z));
        const float start_y = view_.row_of(start.y, view_.scale_at(start.z));
        const float end_x = view_.column_of(end.x, view_.scale_at(end.z));
        const float end_y = view_.row_of(end.y, view_.scale_at(end.z));
        const Vec3 along = {end_x - start_x, end_y - start_y,
                            (end.z - start.z) * scale};
        const float axis_length = length(along);
        if (axis_length < 1e-4F) return;
        const Vec3 axis = along * (1.0F / axis_length);
        // 0 when the cylinder points at the viewer: only its caps show then,
        // and the scene builder covers those with spheres.
        const float side_on = 1.0F - axis.z * axis.z;
        if (side_on < 1e-5F) return;
        const Paint paint = paint_of(cylinder.color, cylinder.atom);

        const int first_row =
            std::max(band_.first, to_sample(std::min(start_y, end_y) - radius));
        const int last_row = std::min(
            band_.end - 1, to_sample(std::max(start_y, end_y) + radius));
        const int first_column =
            std::max(0, to_sample(std::min(start_x, end_x) - radius));
        const int last_column =
            std::min(width_ - 1, to_sample(std::max(start_x, end_x) + radius));
        for (int row = first_row; row <= last_row; ++row) {
            const float dy = static_cast<float>(row) + 0.5F - start_y;
            Sample* sample = &samples_[static_cast<std::size_t>(row) * width_ +
                                       first_column];
            for (int column = first_column; column <= last_column;
                 ++column, ++sample) {
                const float dx = static_cast<float>(column) + 0.5F - start_x;
                // Solve |offset from the axis| = radius for the ray depth z.
                const float along_axis = dx * axis.x + dy * axis.y;
                const float half_b = -axis.z * along_axis;
                const float c = dx * dx + dy * dy - along_axis * along_axis -
                                radius * radius;
                const float discriminant = half_b * half_b - side_on * c;
                if (discriminant < 0.0F) continue;
                const float z = (-half_b + std::sqrt(discriminant)) / side_on;
                const float position = along_axis + z * axis.z;
                if (position < 0.0F || position > axis_length) continue;
                const float depth = start.z + z / scale;
                if (depth > sample->depth) {
                    *sample = {depth, (dx - axis.x * position) / radius,
                               -(dy - axis.y * position) / radius, paint};
                }
            }
        }
    }

    void draw(const Triangle& triangle) {
        const std::array<Vec3, 3> corner = {view_.to_view(triangle.a),
                                            view_.to_view(triangle.b),
                                            view_.to_view(triangle.c)};
        std::array<float, 3> x{};
        std::array<float, 3> y{};
        for (int i = 0; i < 3; ++i) {
            if (view_.is_too_near(corner[i].z)) return;
            x[i] = view_.column_of(corner[i].x, view_.scale_at(corner[i].z));
            y[i] = view_.row_of(corner[i].y, view_.scale_at(corner[i].z));
        }
        const float area =
            (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
        if (std::fabs(area) < 1e-6F) return;
        Vec3 normal =
            normalized(cross(corner[1] - corner[0], corner[2] - corner[0]));
        if (normal.z < 0.0F) normal = normal * -1.0F;  // both sides are visible
        const Paint paint = paint_of(triangle.color, triangle.atom);
        // A curved surface gives each corner a normal; they are blended.
        const bool is_smooth =
            dot(triangle.normals[0], triangle.normals[0]) > 0.0F;
        std::array<Vec3, 3> corner_normal;
        for (std::size_t i = 0; is_smooth && i < 3; ++i) {
            corner_normal[i] = view_.turned(triangle.normals[i]);
        }

        const int first_row =
            std::max(band_.first, to_sample(std::min({y[0], y[1], y[2]})));
        const int last_row =
            std::min(band_.end - 1, to_sample(std::max({y[0], y[1], y[2]})));
        const int first_column =
            std::max(0, to_sample(std::min({x[0], x[1], x[2]})));
        const int last_column =
            std::min(width_ - 1, to_sample(std::max({x[0], x[1], x[2]})));
        for (int row = first_row; row <= last_row; ++row) {
            const float py = static_cast<float>(row) + 0.5F;
            for (int column = first_column; column <= last_column; ++column) {
                const float px = static_cast<float>(column) + 0.5F;
                // Barycentric weights; all >= 0 means the sample is inside.
                const float w0 =
                    ((x[1] - px) * (y[2] - py) - (x[2] - px) * (y[1] - py)) /
                    area;
                const float w1 =
                    ((x[2] - px) * (y[0] - py) - (x[0] - px) * (y[2] - py)) /
                    area;
                const float w2 = 1.0F - w0 - w1;
                if (w0 < 0.0F || w1 < 0.0F || w2 < 0.0F) continue;
                const float depth =
                    w0 * corner[0].z + w1 * corner[1].z + w2 * corner[2].z;
                Sample& sample =
                    samples_[static_cast<std::size_t>(row) * width_ + column];
                if (depth <= sample.depth) continue;
                if (!is_smooth) {
                    sample = {depth, normal.x, normal.y, paint};
                    continue;
                }
                Vec3 blended =
                    normalized(corner_normal[0] * w0 + corner_normal[1] * w1 +
                               corner_normal[2] * w2);
                if (blended.z < 0.0F) blended = blended * -1.0F;
                sample = {depth, blended.x, blended.y, paint};
            }
        }
    }

    Projector view_;
    int width_;
    int height_;
    std::vector<Sample>& samples_;
    const std::vector<std::uint8_t>* marks_ = nullptr;
    RowBand band_{};
    bool holds_translucent_ = false;
};

/*===========================================================================
 *  Depth filters, used by ambient occlusion and outlines
 *==========================================================================*/

/** The size of the sample grid a depth buffer covers. */
struct GridSize {
    int width;
    int height;
};

/** Returns where a row starts; rows past the top or bottom repeat the edge. */
template <class Buffer>
auto row_start(Buffer& buffer, GridSize size, int row) {
    const int inside = std::clamp(row, 0, size.height - 1);
    return &buffer[static_cast<std::size_t>(inside) * size.width];
}

/** Writes the running average of @p line over 2 radius + 1 entries. */
void average_along_row(const float* line, float* averaged, int width,
                       int radius) {
    const auto at = [&](int column) {
        return line[std::clamp(column, 0, width - 1)];
    };
    const float weight = 1.0F / static_cast<float>(2 * radius + 1);
    float sum = 0.0F;
    for (int column = -radius; column <= radius; ++column) sum += at(column);
    for (int column = 0; column < width; ++column) {
        averaged[column] = sum * weight;
        sum += at(column + radius + 1) - at(column - radius);
    }
}

/** Writes the maximum of @p line over 2 radius + 1 entries. */
void maximum_along_row(const float* line, float* highest, int width,
                       int radius) {
    for (int column = 0; column < width; ++column) {
        const int first = std::max(column - radius, 0);
        const int last = std::min(column + radius, width - 1);
        highest[column] = *std::max_element(line + first, line + last + 1);
    }
}

/**
 * Smooths or spreads a depth buffer over a square window.
 *
 * Both filters run along rows, then down columns. The column pass walks
 * whole rows at a time, so memory is read in order.
 */
class DepthFilter {
public:
    /** @param scratch Buffer reused between calls for the row pass. */
    DepthFilter(GridSize size, std::vector<float>& scratch)
        : size_(size), scratch_(scratch) {}

    /**
     * Averages over a (2 radius + 1)-wide square around every sample.
     * Running sums make the cost independent of the radius.
     */
    void box_average(const std::vector<float>& in, std::vector<float>& out,
                     int radius) const {
        filter_rows(in, out, radius, average_along_row);
        const float weight = 1.0F / static_cast<float>(2 * radius + 1);
        for_row_bands(size_.height, [&](RowBand band) {
            std::vector<float> sum(static_cast<std::size_t>(size_.width), 0.0F);
            for (int row = band.first - radius; row <= band.first + radius;
                 ++row) {
                add_row(sum, row_start(scratch_, size_, row), 1.0F);
            }
            for (int row = band.first; row < band.end; ++row) {
                float* averaged = row_start(out, size_, row);
                for (int column = 0; column < size_.width; ++column) {
                    averaged[column] = sum[column] * weight;
                }
                add_row(sum, row_start(scratch_, size_, row + radius + 1),
                        1.0F);
                add_row(sum, row_start(scratch_, size_, row - radius), -1.0F);
            }
        });
    }

    /** Takes the nearest depth in a (2 radius + 1)-wide square. */
    void window_maximum(const std::vector<float>& in, std::vector<float>& out,
                        int radius) const {
        filter_rows(in, out, radius, maximum_along_row);
        for_row_bands(size_.height, [&](RowBand band) {
            for (int row = band.first; row < band.end; ++row) {
                float* highest = row_start(out, size_, row);
                std::copy_n(row_start(scratch_, size_, row), size_.width,
                            highest);
                for (int other = row - radius; other <= row + radius; ++other) {
                    raise_to_row(highest, row_start(scratch_, size_, other));
                }
            }
        });
    }

private:
    /** Applies @p filter_row to every row of @p in, into the scratch buffer. */
    template <class RowFilter>
    void filter_rows(const std::vector<float>& in, std::vector<float>& out,
                     int radius, RowFilter filter_row) const {
        scratch_.resize(in.size());
        out.resize(in.size());
        for_row_bands(size_.height, [&](RowBand band) {
            for (int row = band.first; row < band.end; ++row) {
                filter_row(row_start(in, size_, row),
                           row_start(scratch_, size_, row), size_.width,
                           radius);
            }
        });
    }

    void add_row(std::vector<float>& sum, const float* line, float sign) const {
        for (int column = 0; column < size_.width; ++column) {
            sum[column] += sign * line[column];
        }
    }

    void raise_to_row(float* highest, const float* line) const {
        for (int column = 0; column < size_.width; ++column) {
            highest[column] = std::max(highest[column], line[column]);
        }
    }

    GridSize size_;
    std::vector<float>& scratch_;
};

/*===========================================================================
 *  Halos: the rings drawn around marked atoms
 *==========================================================================*/

/** A mark bit and how far, in samples, its ring reaches. */
struct MarkReach {
    std::uint8_t bit;
    int radius;
};

/**
 * Flags the samples of one row within reach, along the row, of a sample
 * marked with the bit.
 *
 * @param near Receives the bit for flagged samples and 0 for the rest.
 * @return Whether the row holds any marked sample.
 */
auto flag_near_marks(const Sample* line, std::uint8_t* near, int width,
                     MarkReach reach) -> bool {
    const auto is_marked = [line, reach](int column) {
        return (line[column].paint.mark & reach.bit) != 0;
    };
    int marked_before = -reach.radius - 1;  // nearest marked column leftward
    for (int column = 0; column < width; ++column) {
        if (is_marked(column)) marked_before = column;
        near[column] = column - marked_before <= reach.radius ? reach.bit : 0;
    }
    if (marked_before < 0) return false;
    int marked_after = width + reach.radius;  // nearest marked column rightward
    for (int column = width - 1; column >= 0; --column) {
        if (is_marked(column)) marked_after = column;
        if (marked_after - column <= reach.radius) near[column] = reach.bit;
    }
    return true;
}

/** Finds the samples near marked atoms: where their ring is drawn. */
class MarkHalo {
public:
    /**
     * @param halo    Receives the mark bits whose ring covers each sample.
     * @param scratch Buffer reused between calls for the row pass.
     */
    MarkHalo(GridSize size, std::vector<std::uint8_t>& halo,
             std::vector<std::uint8_t>& scratch)
        : size_(size), halo_(halo), scratch_(scratch) {
        const auto count = static_cast<std::size_t>(size.width) * size.height;
        halo_.assign(count, 0);
        scratch_.resize(count);
    }

    /**
     * Adds the bit to every sample within reach (a square window) of a
     * sample whose atom is marked with it.
     */
    void spread(const std::vector<Sample>& samples, MarkReach reach) const {
        if (reach.radius <= 0) return;
        // Rows with no marks are skipped by the column pass, so a small
        // selection costs little.
        std::vector<char> has_marks(static_cast<std::size_t>(size_.height));
        for_row_bands(size_.height, [&](RowBand band) {
            for (int row = band.first; row < band.end; ++row) {
                const bool is_marked = flag_near_marks(
                    row_start(samples, size_, row),
                    row_start(scratch_, size_, row), size_.width, reach);
                has_marks[row] = is_marked ? 1 : 0;
            }
        });
        for_row_bands(size_.height, [&](RowBand band) {
            for (int row = band.first; row < band.end; ++row) {
                gather_rows(row, reach.radius, has_marks);
            }
        });
    }

private:
    /** ORs the flagged rows within @p radius of @p row into its halo. */
    void gather_rows(int row, int radius,
                     const std::vector<char>& has_marks) const {
        std::uint8_t* halo = row_start(halo_, size_, row);
        const int last = std::min(row + radius, size_.height - 1);
        for (int other = std::max(row - radius, 0); other <= last; ++other) {
            if (has_marks[other] == 0) continue;
            const std::uint8_t* near = row_start(scratch_, size_, other);
            for (int column = 0; column < size_.width; ++column) {
                halo[column] |= near[column];
            }
        }
    }

    GridSize size_;
    std::vector<std::uint8_t>& halo_;
    std::vector<std::uint8_t>& scratch_;
};

/*===========================================================================
 *  Shading: nearest surface -> color
 *==========================================================================*/

/** Blinn-Phong for a surface normal, with the specular power tabulated. */
class Light {
public:
    explicit Light(const Lighting& lighting)
        : lighting_(lighting),
          toward_light_(normalized(lighting.direction)),
          // The viewer is at +z, so the half vector is fixed for the frame.
          half_vector_(normalized(toward_light_ + Vec3{0.0F, 0.0F, 1.0F})) {
        for (std::size_t i = 0; i < highlight_.size(); ++i) {
            const float cosine = static_cast<float>(i) /
                                 static_cast<float>(highlight_.size() - 1);
            highlight_[i] = lighting.specular * 255.0F *
                            std::pow(cosine, lighting.shininess);
        }
    }

    /** Returns the brightness multiplier and the added highlight (0..255). */
    [[nodiscard]] auto shade(const Sample& sample) const
        -> std::pair<float, float> {
        const float z_squared = 1.0F - sample.normal_x * sample.normal_x -
                                sample.normal_y * sample.normal_y;
        const Vec3 normal = {sample.normal_x, sample.normal_y,
                             std::sqrt(std::max(z_squared, 0.0F))};
        const float facing_light = std::max(dot(normal, toward_light_), 0.0F);
        const float facing_half =
            std::clamp(dot(normal, half_vector_), 0.0F, 1.0F);
        const auto index = static_cast<std::size_t>(
            facing_half * static_cast<float>(highlight_.size() - 1));
        return {lighting_.ambient + lighting_.diffuse * facing_light,
                highlight_[index]};
    }

private:
    const Lighting& lighting_;
    Vec3 toward_light_;
    Vec3 half_vector_;
    std::array<float, 256> highlight_{};
};

auto to_byte(float value) -> std::uint8_t {
    return static_cast<std::uint8_t>(std::clamp(value, 0.0F, 255.0F));
}

/** The view depths, in angstroms, that fog and the background refer to. */
struct DepthRange {
    float front;       ///< nearest point of the scene's bounding sphere
    float back;        ///< farthest point of it
    float background;  ///< depth given to samples that hit nothing
};

/** Turns one sample into its final color: outline, lighting, occlusion, fog. */
struct SampleShader {
    const Settings& settings;
    const Light& light;
    DepthRange range;
    const std::vector<Sample>& samples;
    const std::vector<float>& depth;
    const std::vector<float>* blurred;      ///< null when occlusion is off
    const std::vector<float>* nearest;      ///< null when outlines are off
    const std::vector<std::uint8_t>* halo;  ///< null when nothing is marked

    [[nodiscard]] auto color(std::size_t i) const -> Color {
        const Sample& sample = samples[i];
        // The ring around marked atoms covers whatever lies beside them.
        const int ring =
            halo == nullptr ? 0 : ((*halo)[i] & ~sample.paint.mark);
        if ((ring & mark_hovered) != 0) return opaque(settings.hover_highlight);
        if ((ring & mark_selected) != 0) {
            return opaque(settings.selection_highlight);
        }
        const bool is_behind_an_edge =
            nearest != nullptr &&
            (*nearest)[i] - depth[i] > settings.outline.depth_step;
        if (is_behind_an_edge) return settings.outline.color;
        if (sample.depth == empty_depth) return settings.background;

        std::pair<float, float> shade = light.shade(sample);
        const float open =
            1.0F - buried_fraction(i) * settings.ambient_occlusion.strength;
        const float brightness = shade.first * open;
        const float highlight = shade.second * open;
        const float distance = std::clamp(
            (range.front - sample.depth) / (range.front - range.back), 0.0F,
            1.0F);
        const float fogged = settings.fog * distance;
        const auto channel = [&](std::uint8_t surface, std::uint8_t behind) {
            const float lit =
                static_cast<float>(surface) * brightness + highlight;
            return to_byte(lit + (static_cast<float>(behind) - lit) * fogged);
        };
        const Color background = settings.background;
        const Paint paint = sample.paint;
        const Color lit = {channel(paint.red, background.red),
                           channel(paint.green, background.green),
                           channel(paint.blue, background.blue), 255};
        return paint.mark == 0 ? lit : tinted(lit, paint.mark);
    }

    /**
     * Returns @p behind seen through the translucent surface @p ghost,
     * whose `paint.mark` is its alpha. The surface is lit but has no
     * outline, occlusion or fog.
     */
    [[nodiscard]] auto seen_through(const Sample& ghost, Color behind) const
        -> Color {
        constexpr float full = 255.0F;
        const std::pair<float, float> shade = light.shade(ghost);
        const float cover = static_cast<float>(ghost.paint.mark) / full;
        const float kept =
            static_cast<float>(behind.alpha) / full * (1.0F - cover);
        const float total = cover + kept;
        if (total <= 0.0F) return behind;
        const auto channel = [&](std::uint8_t surface, std::uint8_t under) {
            const float lit = std::min(
                static_cast<float>(surface) * shade.first + shade.second, full);
            return to_byte((lit * cover + static_cast<float>(under) * kept) /
                           total);
        };
        return {channel(ghost.paint.red, behind.red),
                channel(ghost.paint.green, behind.green),
                channel(ghost.paint.blue, behind.blue), to_byte(total * full)};
    }

private:
    static auto opaque(const Highlight& highlight) -> Color {
        return {highlight.color.red, highlight.color.green,
                highlight.color.blue, 255};
    }

    /** Moves a marked surface's color toward its highlight colors. */
    [[nodiscard]] auto tinted(Color lit, std::uint8_t mark) const -> Color {
        const auto toward = [&lit](const Highlight& highlight) {
            lit = mix(lit, opaque(highlight), highlight.strength);
        };
        if ((mark & mark_selected) != 0) toward(settings.selection_highlight);
        if ((mark & mark_hovered) != 0) toward(settings.hover_highlight);
        return lit;
    }

    /** 0 in the open, up to 1 for a sample deep below its surroundings. */
    [[nodiscard]] auto buried_fraction(std::size_t i) const -> float {
        if (blurred == nullptr) return 0.0F;
        const float below = (*blurred)[i] - samples[i].depth;
        return std::clamp(below / settings.ambient_occlusion.radius, 0.0F,
                          1.0F);
    }
};

/**
 * Averages one supersample block into a pixel.
 *
 * Colors are weighted by alpha so a transparent background does not bleed
 * its color into the antialiased edge of the structure.
 *
 * @param block  First sample of the block's top row.
 * @param stride Samples from one row of the grid to the next.
 */
void average_block(const Color* block, int supersample, std::size_t stride,
                   std::uint8_t* pixel) {
    unsigned red = 0;
    unsigned green = 0;
    unsigned blue = 0;
    unsigned alpha = 0;
    for (int dy = 0; dy < supersample; ++dy, block += stride) {
        for (int dx = 0; dx < supersample; ++dx) {
            red += block[dx].red * block[dx].alpha;
            green += block[dx].green * block[dx].alpha;
            blue += block[dx].blue * block[dx].alpha;
            alpha += block[dx].alpha;
        }
    }
    const unsigned divisor = std::max(alpha, 1U);
    pixel[0] = static_cast<std::uint8_t>(red / divisor);
    pixel[1] = static_cast<std::uint8_t>(green / divisor);
    pixel[2] = static_cast<std::uint8_t>(blue / divisor);
    pixel[3] = static_cast<std::uint8_t>(
        alpha / static_cast<unsigned>(supersample * supersample));
}

/** Averages the supersample blocks of the image rows in @p band. */
void downsample(const std::vector<Color>& shaded, int supersample, Image& image,
                RowBand band) {
    const std::size_t stride =
        static_cast<std::size_t>(image.width) * supersample;
    for (int row = band.first; row < band.end; ++row) {
        const Color* blocks =
            &shaded[static_cast<std::size_t>(row) * supersample * stride];
        std::uint8_t* pixels =
            &image.rgba[static_cast<std::size_t>(row) * image.width * 4];
        for (int column = 0; column < image.width; ++column) {
            average_block(
                blocks + static_cast<std::size_t>(column) * supersample,
                supersample, stride,
                pixels + static_cast<std::size_t>(column) * 4);
        }
    }
}

}  // namespace

auto fit_camera(const Scene& scene) -> Camera {
    Camera camera;
    camera.center = scene.center;
    // A scene of one point has no radius to fit.
    camera.view_radius =
        std::clamp(scene.radius, min_view_radius, max_view_radius);
    return camera;
}

auto project(const Camera& camera, const Settings& settings, Vec3 point)
    -> ImagePoint {
    const Projector projector(camera, settings, 1);
    const Vec3 in_view = projector.to_view(point);
    const float scale = projector.scale_at(in_view.z);
    return {projector.column_of(in_view.x, scale),
            projector.row_of(in_view.y, scale), in_view.z};
}

auto unproject(const Camera& camera, const Settings& settings, ImagePoint point)
    -> Vec3 {
    const Projector projector(camera, settings, 1);
    const float scale = projector.scale_at(point.depth);
    const Vec3 in_view = {
        (point.column - static_cast<float>(projector.width()) * 0.5F) / scale,
        (static_cast<float>(projector.height()) * 0.5F - point.row) / scale,
        point.depth};
    return transposed(camera.rotation) * in_view + camera.center;
}

void Renderer::release_buffers() {
    // A new vector takes the place of each: clear() and `= {}` would keep
    // the memory.
    const auto release = [](auto& buffer) {
        std::remove_reference_t<decltype(buffer)>().swap(buffer);
    };
    release(samples_);
    release(ghosts_);
    release(depth_);
    release(blurred_);
    release(nearest_);
    release(scratch_);
    release(halo_);
    release(halo_scratch_);
    release(shaded_);
}

auto Renderer::pick(const Scene& scene, const Camera& camera,
                    const Settings& settings, Pixel pixel) -> int {
    check_settings(settings);
    const bool is_on_image = pixel.column >= 0 &&
                             pixel.column < settings.width && pixel.row >= 0 &&
                             pixel.row < settings.height;
    if (!is_on_image) return -1;
    const SampleGrid grid(samples_, camera, settings);
    // The middle sample of the pixel's supersample block.
    const int middle = settings.supersample / 2;
    const int sample_row = pixel.row * settings.supersample + middle;
    return grid.clipped_to({sample_row, sample_row + 1})
        .atom_at(scene, pixel.column * settings.supersample + middle);
}

namespace {

/**
 * Returns the depths fog fades between: the front and back of the scene.
 * The background sits just behind the scene, far enough that the rearmost
 * shapes still get an outline against it.
 */
auto depth_range_of(const Scene& scene, const Camera& camera,
                    const Settings& settings) -> DepthRange {
    const float middle = (camera.rotation * (scene.center - camera.center)).z;
    DepthRange range = {middle + scene.radius, middle - scene.radius, 0.0F};
    range.background = range.back - 2.0F * settings.outline.depth_step;
    return range;
}

auto has_translucent_shape(const Scene& scene) -> bool {
    const auto has_one = [](const auto& shapes) {
        return std::any_of(shapes.begin(), shapes.end(), [](const auto& shape) {
            return is_translucent(shape.color);
        });
    };
    return has_one(scene.spheres) || has_one(scene.cylinders) ||
           has_one(scene.triangles);
}

/** Converts a width in image pixels to whole samples. */
auto samples_across(float pixels, const Settings& settings) -> int {
    return static_cast<int>(
        std::lround(pixels * static_cast<float>(settings.supersample)));
}

/** Calls work(index) for every sample of a band of rows. */
template <class Work>
void for_samples_of(RowBand band, int width, Work work) {
    const std::size_t end = static_cast<std::size_t>(band.end) * width;
    for (std::size_t i = static_cast<std::size_t>(band.first) * width; i < end;
         ++i) {
        work(i);
    }
}

}  // namespace

auto Renderer::render(const Scene& scene, const Camera& camera,
                      const Settings& settings) -> const Image& {
    check_settings(settings);
    const SampleGrid grid(samples_, camera, settings);
    const GridSize size = {grid.width(), grid.height()};
    const auto sample_count =
        static_cast<std::size_t>(size.width) * size.height;
    const DepthRange range = depth_range_of(scene, camera, settings);

    // 1. Cast every shape into the samples; give the background a depth.
    //    Translucent shapes go into samples of their own.
    const bool has_translucent = has_translucent_shape(scene);
    const SampleGrid ghost_grid =
        has_translucent ? grid.for_translucent(ghosts_) : grid;
    depth_.resize(sample_count);
    for_row_bands(size.height, [&](RowBand band) {
        grid.clipped_to(band).draw(scene);
        if (has_translucent) ghost_grid.clipped_to(band).draw(scene);
        for_samples_of(band, size.width, [&](std::size_t i) {
            depth_[i] = std::max(samples_[i].depth, range.background);
        });
    });

    // 2. Filter the depths: a blur for occlusion, a maximum for outlines.
    const DepthFilter filter(size, scratch_);
    const AmbientOcclusion& occlusion = settings.ambient_occlusion;
    const bool has_occlusion =
        occlusion.strength > 0.0F && occlusion.radius > 0.0F;
    if (has_occlusion) {
        // Two box averages of half the radius approximate one smooth blur.
        const int radius =
            std::max(1, static_cast<int>(occlusion.radius *
                                         grid.samples_per_angstrom() * 0.5F));
        filter.box_average(depth_, nearest_, radius);
        filter.box_average(nearest_, blurred_, radius);
    }
    const int outline_width =
        samples_across(settings.outline.width_pixels, settings);
    const bool has_outline = outline_width > 0;
    if (has_outline) filter.window_maximum(depth_, nearest_, outline_width);

    // 3. Spread the marks of selected and hovered atoms into rings.
    const bool has_marks = !scene.atom_marks.empty();
    if (has_marks) {
        const MarkHalo halo(size, halo_, halo_scratch_);
        const Highlight& selected = settings.selection_highlight;
        const Highlight& hovered = settings.hover_highlight;
        halo.spread(samples_, {mark_selected,
                               samples_across(selected.halo_pixels, settings)});
        halo.spread(samples_, {mark_hovered,
                               samples_across(hovered.halo_pixels, settings)});
    }

    // 4. Shade every sample, then average samples into pixels.
    const Light light(settings.lighting);
    const SampleShader shader = {settings,
                                 light,
                                 range,
                                 samples_,
                                 depth_,
                                 has_occlusion ? &blurred_ : nullptr,
                                 has_outline ? &nearest_ : nullptr,
                                 has_marks ? &halo_ : nullptr};
    shaded_.resize(sample_count);
    for_row_bands(size.height, [&](RowBand band) {
        for_samples_of(band, size.width, [&](std::size_t i) {
            shaded_[i] = shader.color(i);
            const bool is_seen_through =
                has_translucent && ghosts_[i].depth > samples_[i].depth;
            if (is_seen_through) {
                shaded_[i] = shader.seen_through(ghosts_[i], shaded_[i]);
            }
        });
    });
    image_.width = settings.width;
    image_.height = settings.height;
    image_.rgba.resize(static_cast<std::size_t>(image_.width) * image_.height *
                       4);
    for_row_bands(image_.height, [&](RowBand band) {
        downsample(shaded_, settings.supersample, image_, band);
    });
    return image_;
}

}  // namespace rna_render
