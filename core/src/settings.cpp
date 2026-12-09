/**
 * @file settings.cpp
 * @brief Default settings and their JSON reader and writer.
 *
 * Each settings struct lists its fields once, in a `visit_fields` function.
 * The reader and the writer both walk that list, so a new option is added in
 * one place and the two directions cannot drift apart.
 */

#include "rna_render/settings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace rna_render {

namespace {

/*===========================================================================
 *  Field lists: the single source of truth for the JSON keys
 *==========================================================================*/

template <class Visitor>
void visit_fields(Visitor& visitor, Style& style) {
    visitor.field("select", style.select);
    visitor.field("representation", style.representation);
    visitor.field("color_scheme", style.color_scheme);
    visitor.field("color", style.color);
    visitor.field("sphere_scale", style.sphere_scale);
    visitor.field("ball_scale", style.ball_scale);
    visitor.field("stick_radius", style.stick_radius);
    visitor.field("tube_radius", style.tube_radius);
    visitor.field("tube_smoothness", style.tube_smoothness);
    visitor.field("base_style", style.base_style);
    visitor.field("base_radius", style.base_radius);
    visitor.field("nucleic_trace_atom", style.nucleic_trace_atom);
}

template <class Visitor>
void visit_fields(Visitor& visitor, Palette& palette) {
    visitor.field("element", palette.element);
    visitor.field("element_default", palette.element_default);
    visitor.field("nucleotide", palette.nucleotide);
    visitor.field("nucleotide_default", palette.nucleotide_default);
    visitor.field("chain", palette.chain);
    visitor.field("position_gradient", palette.position_gradient);
    visitor.field("value_gradient", palette.value_gradient);
    visitor.field("value_min", palette.value_min);
    visitor.field("value_max", palette.value_max);
    visitor.field("value_missing", palette.value_missing);
}

template <class Visitor>
void visit_fields(Visitor& visitor, Lighting& lighting) {
    visitor.field("direction", lighting.direction);
    visitor.field("ambient", lighting.ambient);
    visitor.field("diffuse", lighting.diffuse);
    visitor.field("specular", lighting.specular);
    visitor.field("shininess", lighting.shininess);
}

template <class Visitor>
void visit_fields(Visitor& visitor, Outline& outline) {
    visitor.field("width_pixels", outline.width_pixels);
    visitor.field("color", outline.color);
    visitor.field("depth_step", outline.depth_step);
}

template <class Visitor>
void visit_fields(Visitor& visitor, Highlight& highlight) {
    visitor.field("color", highlight.color);
    visitor.field("strength", highlight.strength);
}

template <class Visitor>
void visit_fields(Visitor& visitor, AmbientOcclusion& occlusion) {
    visitor.field("strength", occlusion.strength);
    visitor.field("radius", occlusion.radius);
}

template <class Visitor>
void visit_fields(Visitor& visitor, Settings& settings) {
    visitor.field("width", settings.width);
    visitor.field("height", settings.height);
    visitor.field("background", settings.background);
    visitor.field("supersample", settings.supersample);
    visitor.field("projection", settings.projection);
    visitor.field("field_of_view_degrees", settings.field_of_view_degrees);
    visitor.field("fog", settings.fog);
    visitor.field("lighting", settings.lighting);
    visitor.field("outline", settings.outline);
    visitor.field("ambient_occlusion", settings.ambient_occlusion);
    visitor.field("selection_highlight", settings.selection_highlight);
    visitor.field("palette", settings.palette);
    visitor.field("styles", settings.styles);
}

/*===========================================================================
 *  Enum names
 *==========================================================================*/

template <class Enum>
using EnumNames = std::vector<std::pair<std::string_view, Enum>>;

auto enum_names(Representation /*tag*/) -> EnumNames<Representation> {
    return {{"spheres", Representation::spheres},
            {"sticks", Representation::sticks},
            {"ball_and_stick", Representation::ball_and_stick},
            {"cartoon", Representation::cartoon}};
}

auto enum_names(ColorScheme /*tag*/) -> EnumNames<ColorScheme> {
    return {{"uniform", ColorScheme::uniform},
            {"element", ColorScheme::element},
            {"nucleotide", ColorScheme::nucleotide},
            {"chain", ColorScheme::chain},
            {"position", ColorScheme::position},
            {"value", ColorScheme::value}};
}

auto enum_names(BaseStyle /*tag*/) -> EnumNames<BaseStyle> {
    return {{"none", BaseStyle::none},
            {"ladder", BaseStyle::ladder},
            {"slab", BaseStyle::slab}};
}

auto enum_names(Projection /*tag*/) -> EnumNames<Projection> {
    return {{"perspective", Projection::perspective},
            {"orthographic", Projection::orthographic}};
}

/*===========================================================================
 *  A minimal JSON document (the core takes no dependencies)
 *==========================================================================*/

struct JsonValue {
    enum class Type { null, boolean, number, string, array, object };
    Type type = Type::null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<JsonValue> items;
    std::vector<std::pair<std::string, JsonValue>> members;
};

class JsonParser {
public:
    explicit JsonParser(std::string_view text) : text_(text) {}

    auto parse_document() -> JsonValue {
        JsonValue value = parse_value();
        skip_space();
        if (position_ != text_.size()) fail("unexpected text after the value");
        return value;
    }

private:
    [[noreturn]] void fail(const std::string& what) const {
        throw std::invalid_argument("JSON error at character " +
                                    std::to_string(position_) + ": " + what);
    }

    void skip_space() {
        while (position_ < text_.size() &&
               std::string_view(" \t\r\n").find(text_[position_]) !=
                   std::string_view::npos) {
            ++position_;
        }
    }

    auto peek() -> char {
        skip_space();
        if (position_ == text_.size()) fail("unexpected end");
        return text_[position_];
    }

    void expect(char c) {
        if (peek() != c) fail(std::string("expected '") + c + "'");
        ++position_;
    }

    auto consume_word(std::string_view word) -> bool {
        if (text_.substr(position_, word.size()) != word) return false;
        position_ += word.size();
        return true;
    }

    auto parse_value() -> JsonValue {
        const char c = peek();
        if (c == '{') return parse_object();
        if (c == '[') return parse_array();
        JsonValue value;
        if (c == '"') {
            value.type = JsonValue::Type::string;
            value.string = parse_string();
        } else if (consume_word("true") || consume_word("false")) {
            value.type = JsonValue::Type::boolean;
            value.boolean = c == 't';
        } else if (!consume_word("null")) {
            value.type = JsonValue::Type::number;
            value.number = parse_number();
        }
        return value;
    }

    auto parse_object() -> JsonValue {
        JsonValue object;
        object.type = JsonValue::Type::object;
        expect('{');
        while (peek() != '}') {
            if (!object.members.empty()) expect(',');
            if (peek() != '"') fail("expected a quoted key");
            std::string key = parse_string();
            expect(':');
            object.members.emplace_back(std::move(key), parse_value());
        }
        expect('}');
        return object;
    }

    auto parse_array() -> JsonValue {
        JsonValue array;
        array.type = JsonValue::Type::array;
        expect('[');
        while (peek() != ']') {
            if (!array.items.empty()) expect(',');
            array.items.push_back(parse_value());
        }
        expect(']');
        return array;
    }

    /** Reads a string; \uXXXX escapes are not needed by any setting. */
    auto parse_string() -> std::string {
        std::string result;
        ++position_;  // opening quote
        while (position_ < text_.size() && text_[position_] != '"') {
            char c = text_[position_++];
            if (c == '\\' && position_ < text_.size()) {
                c = text_[position_++];
                if (c == 'n') c = '\n';
                if (c == 't') c = '\t';
            }
            result.push_back(c);
        }
        if (position_ == text_.size()) fail("unterminated string");
        ++position_;  // closing quote
        return result;
    }

    auto parse_number() -> double {
        const std::string rest(text_.substr(position_, 40));
        char* end = nullptr;
        const double number = std::strtod(rest.c_str(), &end);
        if (end == rest.c_str()) fail("expected a value");
        position_ += static_cast<std::size_t>(end - rest.c_str());
        return number;
    }

    std::string_view text_;
    std::size_t position_ = 0;
};

/*===========================================================================
 *  Reading: JSON -> settings
 *==========================================================================*/

[[noreturn]] void fail_setting(const std::string& where,
                               const std::string& what) {
    throw std::invalid_argument("setting '" + where + "' " + what);
}

void read_json(const JsonValue& json, float& value, const std::string& where) {
    if (json.type != JsonValue::Type::number)
        fail_setting(where, "must be a number");
    value = static_cast<float>(json.number);
}

void read_json(const JsonValue& json, int& value, const std::string& where) {
    const bool is_whole = json.type == JsonValue::Type::number &&
                          json.number == std::floor(json.number);
    if (!is_whole) fail_setting(where, "must be a whole number");
    value = static_cast<int>(json.number);
}

void read_json(const JsonValue& json, std::string& value,
               const std::string& where) {
    if (json.type != JsonValue::Type::string)
        fail_setting(where, "must be text");
    value = json.string;
}

void read_json(const JsonValue& json, Color& value, const std::string& where) {
    if (json.type != JsonValue::Type::string) {
        fail_setting(where, "must be a color like \"#rrggbb\" or \"red\"");
    }
    try {
        value = parse_color(json.string);
    } catch (const std::invalid_argument& error) {
        fail_setting(where, error.what());
    }
}

void read_json(const JsonValue& json, Vec3& value, const std::string& where) {
    if (json.type != JsonValue::Type::array || json.items.size() != 3) {
        fail_setting(where, "must be three numbers [x, y, z]");
    }
    read_json(json.items[0], value.x, where);
    read_json(json.items[1], value.y, where);
    read_json(json.items[2], value.z, where);
}

void read_json(const JsonValue& json, std::map<std::string, Color>& value,
               const std::string& where) {
    if (json.type != JsonValue::Type::object) {
        fail_setting(where, "must be an object of name: color");
    }
    // Entries are merged so a caller can recolor one element or base.
    for (const auto& [key, member] : json.members) {
        read_json(member, value[key], where + "." + key);
    }
}

template <class T>
void read_json(const JsonValue& json, T& value, const std::string& where);

template <class T>
void read_json(const JsonValue& json, std::vector<T>& value,
               const std::string& where) {
    if (json.type != JsonValue::Type::array)
        fail_setting(where, "must be a list");
    value.clear();
    for (const JsonValue& item : json.items) {
        const std::string item_where =
            where + "[" + std::to_string(value.size()) + "]";
        read_json(item, value.emplace_back(), item_where);
    }
}

template <class Enum>
void read_enum(const JsonValue& json, Enum& value, const std::string& where) {
    std::string choices;
    for (const auto& [name, choice] : enum_names(Enum{})) {
        if (json.type == JsonValue::Type::string && json.string == name) {
            value = choice;
            return;
        }
        choices += (choices.empty() ? "" : ", ") + std::string(name);
    }
    fail_setting(where, "must be one of: " + choices);
}

/** Fills a struct's fields from a JSON object and rejects unknown keys. */
class JsonReader {
public:
    JsonReader(const JsonValue& object, std::string where)
        : object_(object), where_(std::move(where)) {}

    template <class T>
    void field(const char* key, T& value) {
        known_keys_.emplace_back(key);
        for (const auto& [name, member] : object_.members) {
            if (name == key) {
                read_json(member, value,
                          where_.empty() ? name : where_ + "." + name);
            }
        }
    }

    void reject_unknown_keys() const {
        for (const auto& [name, member] : object_.members) {
            bool is_known = false;
            std::string valid;
            for (const std::string& key : known_keys_) {
                is_known = is_known || key == name;
                valid += (valid.empty() ? "" : ", ") + key;
            }
            if (!is_known) {
                fail_setting(where_.empty() ? name : where_ + "." + name,
                             "is not a setting; valid here: " + valid);
            }
        }
    }

private:
    const JsonValue& object_;
    std::string where_;
    std::vector<std::string> known_keys_;
};

/** Reads an enum by name, or a settings struct through its field list. */
template <class T>
void read_json(const JsonValue& json, T& value, const std::string& where) {
    if constexpr (std::is_enum_v<T>) {
        read_enum(json, value, where);
    } else {
        if (json.type != JsonValue::Type::object) {
            fail_setting(where.empty() ? "(top level)" : where,
                         "must be an object {...}");
        }
        JsonReader reader(json, where);
        visit_fields(reader, value);
        reader.reject_unknown_keys();
    }
}

/*===========================================================================
 *  Writing: settings -> JSON
 *==========================================================================*/

/**
 * Formats with the fewest digits that read back to the same float,
 * preferring plain notation ("20") over an exponent ("2e+01").
 */
auto shortest_float(float value) -> std::string {
    constexpr int max_float_digits = 9;  // always enough to round-trip
    std::array<char, 32> buffer{};
    for (int digits = 1; digits <= max_float_digits; ++digits) {
        std::snprintf(buffer.data(), buffer.size(), "%.*g", digits,
                      static_cast<double>(value));
        const bool reads_back = std::strtof(buffer.data(), nullptr) == value;
        const bool has_exponent =
            std::string_view(buffer.data()).find('e') != std::string_view::npos;
        if (reads_back && !has_exponent) break;
    }
    return buffer.data();
}

auto indentation(int depth) -> std::string {
    return std::string(static_cast<std::size_t>(depth) * 2, ' ');
}

void write_json(std::string& out, float value, int /*depth*/) {
    out += shortest_float(value);
}

void write_json(std::string& out, int value, int /*depth*/) {
    out += std::to_string(value);
}

void write_json(std::string& out, const std::string& value, int /*depth*/) {
    out += '"';
    for (const char c : value) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    out += '"';
}

void write_json(std::string& out, Color value, int /*depth*/) {
    std::array<char, 12> buffer{};
    std::snprintf(buffer.data(), buffer.size(), "\"#%02x%02x%02x", value.red,
                  value.green, value.blue);
    out += buffer.data();
    if (value.alpha != 255) {
        std::snprintf(buffer.data(), buffer.size(), "%02x", value.alpha);
        out += buffer.data();
    }
    out += '"';
}

void write_json(std::string& out, Vec3 value, int /*depth*/) {
    out += "[" + shortest_float(value.x) + ", " + shortest_float(value.y) +
           ", " + shortest_float(value.z) + "]";
}

void write_json(std::string& out, const std::vector<Color>& value, int depth) {
    out += '[';
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (i > 0) out += ", ";
        write_json(out, value[i], depth);
    }
    out += ']';
}

void write_json(std::string& out, const std::map<std::string, Color>& value,
                int depth) {
    out += '{';
    bool is_first = true;
    for (const auto& [key, color] : value) {
        out += is_first ? "" : ", ";
        write_json(out, key, depth);
        out += ": ";
        write_json(out, color, depth);
        is_first = false;
    }
    out += '}';
}

template <class T>
void write_json(std::string& out, const T& value, int depth);

template <class T>
void write_json(std::string& out, const std::vector<T>& value, int depth) {
    out += "[";
    for (std::size_t i = 0; i < value.size(); ++i) {
        out += (i > 0 ? ",\n" : "\n") + indentation(depth + 1);
        write_json(out, value[i], depth + 1);
    }
    out += "\n" + indentation(depth) + "]";
}

/** Writes a struct's fields as the members of one JSON object. */
class JsonWriter {
public:
    JsonWriter(std::string& out, int depth) : out_(out), depth_(depth) {}

    template <class T>
    void field(const char* key, T& value) {
        out_ += (is_first_ ? "\n" : ",\n") + indentation(depth_ + 1) + "\"" +
                key + "\": ";
        write_json(out_, value, depth_ + 1);
        is_first_ = false;
    }

private:
    std::string& out_;
    int depth_;
    bool is_first_ = true;
};

/** Writes an enum by name, or a settings struct through its field list. */
template <class T>
void write_json(std::string& out, const T& value, int depth) {
    if constexpr (std::is_enum_v<T>) {
        for (const auto& [name, choice] : enum_names(T{})) {
            if (choice == value) write_json(out, std::string(name), depth);
        }
    } else {
        out += "{";
        JsonWriter writer(out, depth);
        T copy = value;  // the field lists take a mutable struct
        visit_fields(writer, copy);
        out += "\n" + indentation(depth) + "}";
    }
}

constexpr auto rgb(unsigned hex) -> Color {
    return {static_cast<std::uint8_t>(hex >> 16U),
            static_cast<std::uint8_t>((hex >> 8U) & 0xFFU),
            static_cast<std::uint8_t>(hex & 0xFFU), 255};
}

}  // namespace

/*===========================================================================
 *  Defaults
 *==========================================================================*/

Palette::Palette()
    // Jmol's element colors, the ones most readers already know.
    : element{{"H", rgb(0xFFFFFF)},  {"C", rgb(0x909090)},
              {"N", rgb(0x3050F8)},  {"O", rgb(0xFF0D0D)},
              {"P", rgb(0xFF8000)},  {"S", rgb(0xFFFF30)},
              {"NA", rgb(0xAB5CF2)}, {"MG", rgb(0x8AFF00)},
              {"K", rgb(0x8F40D4)},  {"CA", rgb(0x3DFF00)},
              {"MN", rgb(0x9C7AC7)}, {"FE", rgb(0xE06633)},
              {"ZN", rgb(0x7D80B0)}, {"CL", rgb(0x1FF01F)}},
      nucleotide{{"A", rgb(0xE45756)},
                 {"C", rgb(0x4C78A8)},
                 {"G", rgb(0x54A24B)},
                 {"U", rgb(0xF2A93B)}},
      chain{rgb(0x4E79A7), rgb(0xF28E2B), rgb(0x59A14F), rgb(0xE15759),
            rgb(0xB07AA1), rgb(0x76B7B2), rgb(0xEDC948), rgb(0x9C755F)},
      position_gradient{rgb(0x3B4CC0), rgb(0x45B5C4), rgb(0x60C060),
                        rgb(0xE8D04A), rgb(0xD0312D)},
      value_gradient{rgb(0xF7F7F7), rgb(0xFDAE61), rgb(0xD7191C)} {}

Settings::Settings() {
    Style nucleic;
    nucleic.select = "nucleic";
    Style protein;
    protein.select = "protein";
    protein.color_scheme = ColorScheme::chain;
    Style ligands_and_ions;
    ligands_and_ions.select = "other";
    ligands_and_ions.representation = Representation::ball_and_stick;
    ligands_and_ions.color_scheme = ColorScheme::element;
    styles = {nucleic, protein, ligands_and_ions};
}

/*===========================================================================
 *  Public functions
 *==========================================================================*/

auto parse_color(std::string_view text) -> Color {
    struct NamedColor {
        std::string_view name;
        unsigned hex;
    };
    // PyMOL's values for the names it shares, so its users get what they
    // expect.
    static constexpr std::array<NamedColor, 27> named_colors = {{
        {"red", 0xFF0000},     {"green", 0x00FF00},   {"blue", 0x0000FF},
        {"yellow", 0xFFFF00},  {"orange", 0xFF8000},  {"cyan", 0x00FFFF},
        {"magenta", 0xFF00FF}, {"white", 0xFFFFFF},   {"black", 0x000000},
        {"gray", 0x808080},    {"grey", 0x808080},    {"salmon", 0xFF9999},
        {"pink", 0xFFA6D9},    {"purple", 0xBF00BF},  {"brown", 0xA66B33},
        {"teal", 0x00BFBF},    {"lime", 0x80FF80},    {"wheat", 0xFCD1A6},
        {"slate", 0x8080FF},   {"forest", 0x339933},  {"firebrick", 0xB32222},
        {"marine", 0x0080FF},  {"hotpink", 0xFF0080}, {"violet", 0xFF80FF},
        {"olive", 0xC4B300},   {"skyblue", 0x3380CC}, {"lightblue", 0xBFBFFF},
    }};
    for (const NamedColor& named : named_colors) {
        if (named.name == text) return rgb(named.hex);
    }
    const bool is_hex = (text.size() == 7 || text.size() == 9) &&
                        text.front() == '#' &&
                        text.find_first_not_of("0123456789abcdefABCDEF", 1) ==
                            std::string_view::npos;
    if (!is_hex) {
        throw std::invalid_argument(
            "'" + std::string(text) +
            "' is not a color: use \"#rrggbb\", \"#rrggbbaa\" or a name such "
            "as red, blue, gray, salmon, slate, forest, marine");
    }
    const unsigned long digits =
        std::strtoul(std::string(text.substr(1)).c_str(), nullptr, 16);
    if (text.size() == 7) return rgb(static_cast<unsigned>(digits));
    Color color = rgb(static_cast<unsigned>(digits >> 8U));
    color.alpha = static_cast<std::uint8_t>(digits & 0xFFU);
    return color;
}

namespace {

/** Collects the keys of a field list. */
struct KeyCollector {
    std::vector<std::string> keys;
    template <class T>
    void field(const char* key, T& /*value*/) {
        keys.emplace_back(key);
    }
};

}  // namespace

auto style_size_options() -> std::vector<std::string> {
    KeyCollector collector;
    Style style;
    visit_fields(collector, style);
    // These four say which atoms a rule draws and in what color; the display
    // keeps that per atom, so they are not options of a group of atoms.
    const auto is_per_atom = [](const std::string& key) {
        return key == "select" || key == "representation" ||
               key == "color_scheme" || key == "color";
    };
    collector.keys.erase(std::remove_if(collector.keys.begin(),
                                        collector.keys.end(), is_per_atom),
                         collector.keys.end());
    return collector.keys;
}

auto settings_from_json(std::string_view json) -> Settings {
    Settings settings;
    update_settings_from_json(settings, json);
    return settings;
}

void update_settings_from_json(Settings& settings, std::string_view json) {
    Settings updated = settings;  // so a bad key leaves the settings untouched
    read_json(JsonParser(json).parse_document(), updated, "");
    settings = std::move(updated);
}

void update_style_from_json(Style& style, std::string_view json) {
    Style updated = style;
    read_json(JsonParser(json).parse_document(), updated, "");
    style = std::move(updated);
}

auto settings_to_json(const Settings& settings) -> std::string {
    std::string out;
    write_json(out, settings, 0);
    out += "\n";
    return out;
}

}  // namespace rna_render
