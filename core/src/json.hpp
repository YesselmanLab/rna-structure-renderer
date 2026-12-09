#pragma once

/**
 * @file json.hpp
 * @brief A minimal JSON reader, private to the core (which takes no
 *        dependencies): a parsed document and readers for single values.
 */

#include <cmath>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rna_render/math.hpp"
#include "rna_render/settings.hpp"

namespace rna_render::json_detail {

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
        const bool is_nested = c == '{' || c == '[';
        if (is_nested) {
            // No document here nests deeper than 4; deep nesting would
            // overflow the stack.
            constexpr int max_nesting = 32;
            if (++nesting_ > max_nesting) fail("nested too deep");
            JsonValue value = c == '{' ? parse_object() : parse_array();
            --nesting_;
            return value;
        }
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
        // strtod also reads "nan", "inf" and hexadecimal, which JSON has not.
        const bool starts_as_number =
            !rest.empty() && (rest.front() == '-' ||
                              (rest.front() >= '0' && rest.front() <= '9'));
        if (end == rest.c_str() || !starts_as_number ||
            !std::isfinite(number)) {
            fail("expected a value");
        }
        position_ += static_cast<std::size_t>(end - rest.c_str());
        return number;
    }

    std::string_view text_;
    int nesting_ = 0;
    std::size_t position_ = 0;
};

/*===========================================================================
 *  Reading single values; `where` names the key in error messages
 *==========================================================================*/

[[noreturn]] inline void fail_setting(const std::string& where,
                                      const std::string& what) {
    throw std::invalid_argument("setting '" + where + "' " + what);
}

inline void read_json(const JsonValue& json, float& value,
                      const std::string& where) {
    if (json.type != JsonValue::Type::number)
        fail_setting(where, "must be a number");
    // Beyond this a double does not fit a float.
    constexpr double largest = 1e30;
    if (std::abs(json.number) > largest) fail_setting(where, "is too large");
    value = static_cast<float>(json.number);
}

inline void read_json(const JsonValue& json, int& value,
                      const std::string& where) {
    const bool is_whole = json.type == JsonValue::Type::number &&
                          json.number == std::floor(json.number);
    if (!is_whole) fail_setting(where, "must be a whole number");
    constexpr double largest = 2e9;  // fits an int
    if (std::abs(json.number) > largest) fail_setting(where, "is too large");
    value = static_cast<int>(json.number);
}

inline void read_json(const JsonValue& json, std::string& value,
                      const std::string& where) {
    if (json.type != JsonValue::Type::string)
        fail_setting(where, "must be text");
    value = json.string;
}

inline void read_json(const JsonValue& json, Color& value,
                      const std::string& where) {
    if (json.type != JsonValue::Type::string) {
        fail_setting(where, "must be a color like \"#rrggbb\" or \"red\"");
    }
    try {
        value = parse_color(json.string);
    } catch (const std::invalid_argument& error) {
        fail_setting(where, error.what());
    }
}

inline void read_json(const JsonValue& json, Vec3& value,
                      const std::string& where) {
    if (json.type != JsonValue::Type::array || json.items.size() != 3) {
        fail_setting(where, "must be three numbers [x, y, z]");
    }
    read_json(json.items[0], value.x, where);
    read_json(json.items[1], value.y, where);
    read_json(json.items[2], value.z, where);
}

/** Returns @p text as a JSON string, quotes included. */
inline auto quoted(std::string_view text) -> std::string {
    // Structure files are ASCII; a damaged one may hold any byte. Control
    // characters are escaped and bytes past ASCII become '?', so the result
    // is always valid JSON and valid UTF-8.
    constexpr char hex[] = "0123456789abcdef";
    std::string out = "\"";
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x20) {
            out += "\\u00";
            out += hex[byte >> 4];
            out += hex[byte & 15];
            continue;
        }
        if (c == '"' || c == '\\') out += '\\';
        out += byte < 0x80 ? c : '?';
    }
    return out + '"';
}

/** Returns the member of an object called @p key, or null when absent. */
inline auto find_member(const JsonValue& object, std::string_view key)
    -> const JsonValue* {
    for (const auto& [name, member] : object.members) {
        if (name == key) return &member;
    }
    return nullptr;
}

}  // namespace rna_render::json_detail
