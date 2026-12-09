/**
 * @file commands.cpp
 * @brief Parses PyMOL-style command text and calls the Viewer.
 */

#include "rna_render/commands.hpp"

#include <array>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <vector>

#include "rna_render/viewer.hpp"

namespace rna_render {

namespace {

using Arguments = std::vector<std::string>;

auto trimmed(std::string_view text) -> std::string_view {
    constexpr std::string_view spaces = " \t\r";
    const std::size_t first = text.find_first_not_of(spaces);
    if (first == std::string_view::npos) return {};
    return text.substr(first, text.find_last_not_of(spaces) - first + 1);
}

/** Returns where the first comma outside [ ] and ( ) is, or npos. */
auto find_separating_comma(std::string_view text) -> std::size_t {
    int depth = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '[' || c == '(') ++depth;
        if (c == ']' || c == ')') --depth;
        if (c == ',' && depth <= 0) return i;
    }
    return std::string_view::npos;
}

/**
 * Splits the text after a command name at commas into at most @p max_count
 * arguments; the last one keeps any further commas, since it is the
 * selection and selections may contain them. A comma inside brackets, as
 * in the vector [1, 0, 0], does not split.
 */
auto split_arguments(std::string_view text, std::size_t max_count)
    -> Arguments {
    Arguments arguments;
    text = trimmed(text);
    while (!text.empty()) {
        const bool is_last = arguments.size() + 1 == max_count;
        const std::size_t comma =
            is_last ? std::string_view::npos : find_separating_comma(text);
        arguments.emplace_back(trimmed(text.substr(0, comma)));
        text = comma == std::string_view::npos
                   ? std::string_view{}
                   : trimmed(text.substr(comma + 1));
    }
    return arguments;
}

/** Returns argument @p index, or @p fallback when it was not given. */
auto argument_or(const Arguments& arguments, std::size_t index,
                 std::string_view fallback) -> std::string_view {
    const bool is_given = index < arguments.size() && !arguments[index].empty();
    return is_given ? std::string_view(arguments[index]) : fallback;
}

auto required(const Arguments& arguments, std::size_t index, const char* what)
    -> std::string_view {
    if (index >= arguments.size() || arguments[index].empty()) {
        throw std::invalid_argument(std::string("needs ") + what);
    }
    return arguments[index];
}

auto to_number(std::string_view text, const char* what) -> float {
    const std::string copy(text);
    char* end = nullptr;
    const float number = std::strtof(copy.c_str(), &end);
    const bool is_number = !copy.empty() && end == copy.c_str() + copy.size() &&
                           std::isfinite(number);
    if (!is_number) {
        throw std::invalid_argument("'" + copy + "' is not " + what);
    }
    return number;
}

/** Reads "[x, y, z]" (the brackets are optional). */
auto to_vector(std::string_view text) -> Vec3 {
    const bool has_brackets =
        text.size() >= 2 && text.front() == '[' && text.back() == ']';
    if (has_brackets) text = text.substr(1, text.size() - 2);
    const Arguments numbers = split_arguments(text, 4);
    if (numbers.size() != 3) {
        throw std::invalid_argument(
            "a vector is three numbers, such as [10, 0, 0]");
    }
    return {to_number(numbers[0], "a number"),
            to_number(numbers[1], "a number"),
            to_number(numbers[2], "a number")};
}

/** Returns @p degrees about the axis called x, y or z. */
auto turn_about(std::string_view axis, float degrees) -> Vec3 {
    if (axis != "x" && axis != "y" && axis != "z") {
        throw std::invalid_argument("the axis must be x, y or z");
    }
    return {axis == "x" ? degrees : 0.0F, axis == "y" ? degrees : 0.0F,
            axis == "z" ? degrees : 0.0F};
}

auto representation_named(std::string_view name) -> Representation {
    if (name == "cartoon") return Representation::cartoon;
    if (name == "sticks" || name == "stick") return Representation::sticks;
    if (name == "spheres" || name == "sphere") return Representation::spheres;
    if (name == "ball_and_stick") return Representation::ball_and_stick;
    throw std::invalid_argument(
        "'" + std::string(name) +
        "' is not a representation: use cartoon, sticks, spheres or "
        "ball_and_stick");
}

/** `hide` and `hide everything` mean every representation. */
auto representation_to_hide(std::string_view name)
    -> std::optional<Representation> {
    if (name.empty() || name == "everything") return std::nullopt;
    return representation_named(name);
}

/*===========================================================================
 *  One function per command: (viewer, arguments) -> what to report
 *==========================================================================*/

auto select(Viewer& viewer, const Arguments& arguments) -> std::string {
    const bool has_name = arguments.size() == 2;
    const std::string name(has_name ? arguments[0] : "sele");
    const std::string_view expression =
        required(arguments, has_name ? 1 : 0, "a selection");
    const int count = viewer.select(name, expression);
    return "selection \"" + name + "\" defined with " + std::to_string(count) +
           " atoms";
}

auto deselect(Viewer& viewer, const Arguments& /*arguments*/) -> std::string {
    viewer.deselect();
    return "";
}

auto delete_named(Viewer& viewer, const Arguments& arguments) -> std::string {
    viewer.delete_named(
        required(arguments, 0, "the name of a selection or an object"));
    return "";
}

auto disable(Viewer& viewer, const Arguments& arguments) -> std::string {
    viewer.disable(argument_or(arguments, 0, "all"));
    return "";
}

auto enable(Viewer& viewer, const Arguments& arguments) -> std::string {
    viewer.enable(argument_or(arguments, 0, "all"));
    return "";
}

auto translate(Viewer& viewer, const Arguments& arguments) -> std::string {
    const Vec3 offset = to_vector(required(arguments, 0, "a vector [x, y, z]"));
    viewer.save_undo_point();
    viewer.shift_object(required(arguments, 1, "an object"), offset);
    return "";
}

auto rotate(Viewer& viewer, const Arguments& arguments) -> std::string {
    const std::string_view axis = required(arguments, 0, "an axis: x, y or z");
    const float degrees =
        to_number(required(arguments, 1, "an angle"), "an angle in degrees");
    const Vec3 turn = turn_about(axis, degrees);
    viewer.save_undo_point();
    viewer.turn_object(required(arguments, 2, "an object"), turn);
    return "";
}

auto undo(Viewer& viewer, const Arguments& /*arguments*/) -> std::string {
    return viewer.undo() ? "" : "nothing to undo";
}

auto redo(Viewer& viewer, const Arguments& /*arguments*/) -> std::string {
    return viewer.redo() ? "" : "nothing to redo";
}

auto count_atoms(Viewer& viewer, const Arguments& arguments) -> std::string {
    return std::to_string(
               viewer.count_atoms(argument_or(arguments, 0, "all"))) +
           " atoms";
}

auto show(Viewer& viewer, const Arguments& arguments) -> std::string {
    viewer.show(
        representation_named(required(arguments, 0, "a representation")),
        argument_or(arguments, 1, "all"));
    return "";
}

auto hide(Viewer& viewer, const Arguments& arguments) -> std::string {
    viewer.hide(representation_to_hide(argument_or(arguments, 0, "")),
                argument_or(arguments, 1, "all"));
    return "";
}

auto show_as(Viewer& viewer, const Arguments& arguments) -> std::string {
    const Representation representation =
        representation_named(required(arguments, 0, "a representation"));
    viewer.show_only(representation, argument_or(arguments, 1, "all"));
    return "";
}

auto color(Viewer& viewer, const Arguments& arguments) -> std::string {
    viewer.color(required(arguments, 0, "a color"),
                 argument_or(arguments, 1, "all"));
    return "";
}

auto set(Viewer& viewer, const Arguments& arguments) -> std::string {
    viewer.set_option(required(arguments, 0, "an option name"),
                      required(arguments, 1, "a value"),
                      argument_or(arguments, 2, ""));
    return "";
}

auto background_color(Viewer& viewer, const Arguments& arguments)
    -> std::string {
    viewer.set_option("background", required(arguments, 0, "a color"));
    return "";
}

auto remove(Viewer& viewer, const Arguments& arguments) -> std::string {
    const int count = viewer.remove(required(arguments, 0, "a selection"));
    return "removed " + std::to_string(count) + " atoms";
}

auto zoom(Viewer& viewer, const Arguments& arguments) -> std::string {
    viewer.zoom_to(argument_or(arguments, 0, "all"));
    return "";
}

auto center(Viewer& viewer, const Arguments& arguments) -> std::string {
    viewer.center_on(argument_or(arguments, 0, "all"));
    return "";
}

auto orient(Viewer& viewer, const Arguments& arguments) -> std::string {
    viewer.orient(argument_or(arguments, 0, "all"));
    return "";
}

auto turn(Viewer& viewer, const Arguments& arguments) -> std::string {
    const std::string_view axis = required(arguments, 0, "an axis: x, y or z");
    const float degrees =
        to_number(required(arguments, 1, "an angle"), "an angle in degrees");
    const Vec3 turn = turn_about(axis, degrees);
    viewer.rotate(turn.x, turn.y, turn.z);
    return "";
}

auto reset(Viewer& viewer, const Arguments& /*arguments*/) -> std::string {
    viewer.reset_view();
    return "";
}

auto frame(Viewer& viewer, const Arguments& arguments) -> std::string {
    const float number =
        to_number(required(arguments, 0, "a frame number"), "a frame number");
    // Commands count frames from 1, as PyMOL does; the Viewer counts from 0.
    viewer.set_frame(static_cast<int>(number) - 1);
    return "";
}

auto loading_is_elsewhere(Viewer& /*viewer*/, const Arguments& /*arguments*/)
    -> std::string {
    throw std::invalid_argument(
        "loading is done by the host: use Viewer.fetch / Viewer(path) in "
        "Python, viewer.fetch / loadStructure in JavaScript");
}

struct Command {
    std::string_view name;
    std::size_t max_arguments;
    std::string (*run)(Viewer&, const Arguments&);
};

constexpr std::array<Command, 27> command_table = {{
    {"undo", 1, undo},
    {"redo", 1, redo},
    {"select", 2, select},
    {"deselect", 1, deselect},
    {"delete", 1, delete_named},
    {"disable", 1, disable},
    {"enable", 1, enable},
    {"translate", 2, translate},
    {"rotate", 3, rotate},
    {"count_atoms", 1, count_atoms},
    {"show", 2, show},
    {"hide", 2, hide},
    {"as", 2, show_as},
    {"color", 2, color},
    {"set", 3, set},
    {"bg_color", 1, background_color},
    {"remove", 1, remove},
    {"zoom", 1, zoom},
    {"center", 1, center},
    {"orient", 1, orient},
    {"turn", 2, turn},
    {"reset", 1, reset},
    {"frame", 1, frame},
    {"fetch", 1, loading_is_elsewhere},
    {"load", 1, loading_is_elsewhere},
    // PyMOL spellings people type from habit.
    {"colour", 2, color},
    {"bg_colour", 1, background_color},
}};

/** Runs one command line; returns what it reported. */
auto run_command(Viewer& viewer, std::string_view line) -> std::string {
    const std::size_t name_end = line.find_first_of(" \t,");
    const std::string_view name = line.substr(0, name_end);
    const std::string_view rest = name_end == std::string_view::npos
                                      ? std::string_view{}
                                      : line.substr(name_end);
    std::string known;
    for (const Command& command : command_table) {
        if (command.name != name) {
            known += " " + std::string(command.name);
            continue;
        }
        try {
            return command.run(viewer,
                               split_arguments(rest, command.max_arguments));
        } catch (const std::invalid_argument& error) {
            throw std::invalid_argument(std::string(name) + ": " +
                                        error.what());
        }
    }
    throw std::invalid_argument("unknown command '" + std::string(name) +
                                "'; the commands are:" + known);
}

}  // namespace

auto run_commands(Viewer& viewer, std::string_view commands) -> std::string {
    std::string report;
    std::size_t start = 0;
    while (start < commands.size()) {
        std::size_t end = commands.find_first_of(";\n", start);
        if (end == std::string_view::npos) end = commands.size();
        std::string_view line = commands.substr(start, end - start);
        line = trimmed(line);
        start = end + 1;
        // Only a whole line can be a comment: colors are written "#rrggbb".
        if (line.empty() || line.front() == '#') continue;
        const std::string result = run_command(viewer, line);
        if (!result.empty()) report += result + "\n";
    }
    return report;
}

}  // namespace rna_render
