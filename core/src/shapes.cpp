/**
 * @file shapes.cpp
 * @brief Shapes an application adds to a scene, read from JSON.
 */

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <stdexcept>
#include <string>

#include "json.hpp"
#include "rna_render/scene.hpp"

namespace rna_render {

namespace {

using json_detail::fail_setting;
using json_detail::find_member;
using json_detail::JsonParser;
using json_detail::JsonValue;
using json_detail::read_json;

constexpr Color default_shape_color = {128, 128, 128, 255};
// Flat sides around a cone; enough that its outline reads as round.
constexpr int cone_side_count = 24;

/** Fails unless @p json is an object whose keys are all in @p keys. */
void check_keys(const JsonValue& json, const std::string& where,
                std::initializer_list<std::string_view> keys) {
    if (json.type != JsonValue::Type::object) {
        fail_setting(where, "must be an object");
    }
    std::string valid;
    for (const std::string_view key : keys) valid += " " + std::string(key);
    for (const auto& [name, member] : json.members) {
        const bool is_known =
            std::find(keys.begin(), keys.end(), name) != keys.end();
        if (!is_known) {
            fail_setting(where + "." + name,
                         "is not a key; valid here:" + valid);
        }
    }
}

/** One entry of a shape list: reads its keys, naming them in errors. */
class Entry {
public:
    Entry(const JsonValue& json, std::string where,
          std::initializer_list<std::string_view> keys)
        : json_(json), where_(std::move(where)) {
        check_keys(json, where_, keys);
    }

    /** Reads a key that must be present. */
    template <class Value>
    [[nodiscard]] auto required(std::string_view key) const -> Value {
        const JsonValue* member = find_member(json_, key);
        if (member == nullptr) fail_setting(where_, "needs \"" + path(key));
        Value value{};
        read_json(*member, value, path(key));
        return value;
    }

    /** Reads a key that may be left out. */
    template <class Value>
    [[nodiscard]] auto optional(std::string_view key, Value fallback) const
        -> Value {
        const JsonValue* member = find_member(json_, key);
        if (member != nullptr) read_json(*member, fallback, path(key));
        return fallback;
    }

    [[nodiscard]] auto color() const -> Color {
        Color color = default_shape_color;
        const JsonValue* member = find_member(json_, "color");
        if (member != nullptr) read_json(*member, color, path("color"));
        return color;
    }

    /** Returns the tag a click reports, or -1 when the shape has none. */
    [[nodiscard]] auto tag() const -> int {
        int tag = -1;
        const JsonValue* member = find_member(json_, "tag");
        if (member != nullptr) read_json(*member, tag, path("tag"));
        if (tag < -1) fail_setting(path("tag"), "must be 0 or more");
        return tag;
    }

private:
    [[nodiscard]] auto path(std::string_view key) const -> std::string {
        return where_ + "." + std::string(key);
    }

    const JsonValue& json_;
    std::string where_;
};

/** Reads one entry of "spheres". */
void add_sphere(Shapes& shapes, const Entry& entry) {
    shapes.spheres.push_back({entry.required<Vec3>("center"),
                              entry.required<float>("radius"), entry.color(),
                              entry.tag()});
}

/** A cylinder gets a sphere on each end, so its ends are round. */
void add_cylinder(Shapes& shapes, const Entry& entry) {
    const Cylinder cylinder = {
        entry.required<Vec3>("start"), entry.required<Vec3>("end"),
        entry.required<float>("radius"), entry.color(), entry.tag()};
    shapes.cylinders.push_back(cylinder);
    for (const Vec3 end : {cylinder.start, cylinder.end}) {
        shapes.spheres.push_back(
            {end, cylinder.radius, cylinder.color, cylinder.atom});
    }
}

/** A cone is drawn as flat triangles: its side and the disc that closes it. */
void add_cone(Shapes& shapes, const Entry& entry) {
    const Vec3 base = entry.required<Vec3>("base");
    const Vec3 tip = entry.required<Vec3>("tip");
    const float radius = entry.required<float>("radius");
    const Color color = entry.color();
    const int tag = entry.tag();
    const Vec3 axis = normalized(tip - base);
    // Any direction not along the axis gives a first rim direction.
    const Vec3 helper =
        std::fabs(axis.x) < 0.9F ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    const Vec3 side = normalized(cross(axis, helper));
    const Vec3 other = cross(axis, side);
    const auto rim = [&](int step) {
        const float angle = 2.0F * 3.14159265F * static_cast<float>(step) /
                            static_cast<float>(cone_side_count);
        return base +
               (side * std::cos(angle) + other * std::sin(angle)) * radius;
    };
    for (int step = 0; step < cone_side_count; ++step) {
        shapes.triangles.push_back({tip, rim(step), rim(step + 1), color, tag});
        shapes.triangles.push_back(
            {base, rim(step + 1), rim(step), color, tag});
    }
}

/**
 * A ring (a torus) is drawn as a closed chain of short rods around its
 * axis. With "degrees" below 360 it is an arc that starts at "from", a
 * direction from the center.
 */
void add_ring(Shapes& shapes, const Entry& entry) {
    constexpr float full_turn = 360.0F;
    constexpr float degrees_per_rod = 6.0F;
    const Vec3 center = entry.required<Vec3>("center");
    const Vec3 axis_given = entry.required<Vec3>("axis");
    const float radius = entry.required<float>("radius");
    const float thickness = entry.required<float>("thickness");
    const float degrees = entry.optional("degrees", full_turn);
    const Color color = entry.color();
    const int tag = entry.tag();
    const bool is_usable =
        length(axis_given) > 0.0F && degrees > 0.0F && degrees <= full_turn;
    if (!is_usable) {
        fail_setting("rings",
                     "need an axis with a length and degrees in "
                     "(0, 360]");
    }
    const Vec3 axis = normalized(axis_given);
    const Vec3 helper =
        std::fabs(axis.x) < 0.9F ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    Vec3 side = entry.optional("from", cross(axis, helper));
    side = side - axis * dot(side, axis);  // "from" need not be square to it
    if (length(side) <= 0.0F) side = cross(axis, helper);
    side = normalized(side);
    const Vec3 other = cross(axis, side);
    const int rod_count =
        std::max(1, static_cast<int>(std::ceil(degrees / degrees_per_rod)));
    const auto point_at = [&](int step) {
        const float angle = degrees * 3.14159265F / 180.0F *
                            static_cast<float>(step) /
                            static_cast<float>(rod_count);
        return center +
               (side * std::cos(angle) + other * std::sin(angle)) * radius;
    };
    shapes.spheres.push_back({point_at(0), thickness, color, tag});
    for (int step = 0; step < rod_count; ++step) {
        shapes.cylinders.push_back(
            {point_at(step), point_at(step + 1), thickness, color, tag});
        shapes.spheres.push_back({point_at(step + 1), thickness, color, tag});
    }
}

/** Reads one entry of "triangles". */
void add_triangle(Shapes& shapes, const Entry& entry) {
    shapes.triangles.push_back(
        {entry.required<Vec3>("a"), entry.required<Vec3>("b"),
         entry.required<Vec3>("c"), entry.color(), entry.tag()});
}

/** One kind of shape: its list's name, its keys and how an entry is added. */
struct ShapeKind {
    std::string_view list;
    std::initializer_list<std::string_view> keys;
    void (*add)(Shapes&, const Entry&);
};

}  // namespace

namespace {

/**
 * Rejects shapes too far away or too large to draw: a million angstroms is
 * a thousand times the largest structure.
 *
 * @throws std::invalid_argument naming the limit.
 */
void check_sizes(const Shapes& shapes) {
    constexpr float farthest = 1e6F;
    const auto check = [](std::initializer_list<Vec3> points, float radius) {
        bool is_drawable = radius >= 0.0F && radius <= farthest;
        for (const Vec3 point : points) {
            is_drawable = is_drawable && std::abs(point.x) <= farthest &&
                          std::abs(point.y) <= farthest &&
                          std::abs(point.z) <= farthest;
        }
        if (!is_drawable) {
            fail_setting("shapes",
                         "need coordinates within 1e6 of the origin and a "
                         "radius between 0 and 1e6");
        }
    };
    for (const Sphere& sphere : shapes.spheres) {
        check({sphere.center}, sphere.radius);
    }
    for (const Cylinder& cylinder : shapes.cylinders) {
        check({cylinder.start, cylinder.end}, cylinder.radius);
    }
    for (const Triangle& triangle : shapes.triangles) {
        check({triangle.a, triangle.b, triangle.c}, 0.0F);
    }
}

}  // namespace

auto shapes_from_json(std::string_view json) -> Shapes {
    const std::array<ShapeKind, 5> kinds = {{
        {"rings",
         {"center", "axis", "radius", "thickness", "degrees", "from", "color",
          "tag"},
         add_ring},
        {"spheres", {"center", "radius", "color", "tag"}, add_sphere},
        {"cylinders", {"start", "end", "radius", "color", "tag"}, add_cylinder},
        {"cones", {"base", "tip", "radius", "color", "tag"}, add_cone},
        {"triangles", {"a", "b", "c", "color", "tag"}, add_triangle},
    }};
    const JsonValue document = JsonParser(json).parse_document();
    check_keys(document, "shapes",
               {"spheres", "cylinders", "cones", "triangles", "rings"});
    Shapes shapes;
    for (const ShapeKind& kind : kinds) {
        const JsonValue* list = find_member(document, kind.list);
        if (list == nullptr) continue;
        if (list->type != JsonValue::Type::array) {
            fail_setting(std::string(kind.list), "must be a list");
        }
        for (std::size_t i = 0; i < list->items.size(); ++i) {
            const std::string where =
                std::string(kind.list) + "[" + std::to_string(i) + "]";
            kind.add(shapes, Entry(list->items[i], where, kind.keys));
        }
    }
    check_sizes(shapes);
    return shapes;
}

void add_shapes(Scene& scene, const Shapes& shapes) {
    scene.spheres.insert(scene.spheres.end(), shapes.spheres.begin(),
                         shapes.spheres.end());
    scene.cylinders.insert(scene.cylinders.end(), shapes.cylinders.begin(),
                           shapes.cylinders.end());
    scene.triangles.insert(scene.triangles.end(), shapes.triangles.begin(),
                           shapes.triangles.end());
}

}  // namespace rna_render
