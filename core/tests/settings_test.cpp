/**
 * @file settings_test.cpp
 * @brief Settings defaults and their JSON form.
 */

#include "rna_render/settings.hpp"

#include "check.hpp"

using namespace rna_render;

namespace {

/** Returns the error text settings_from_json gives for @p json. */
auto error_for(const std::string& json) -> std::string {
    try {
        (void)settings_from_json(json);
    } catch (const std::invalid_argument& error) {
        return error.what();
    }
    return "";
}

auto mentions(const std::string& text, const std::string& word) -> bool {
    return text.find(word) != std::string::npos;
}

}  // namespace

void run_tests(const std::string& /*fixture_dir*/) {
    const std::string defaults = settings_to_json(Settings{});
    CHECK_EQUAL(settings_to_json(settings_from_json(defaults)), defaults,
                "the defaults survive a round trip");
    CHECK_EQUAL(settings_to_json(settings_from_json("{}")), defaults,
                "an empty object is the defaults");

    Settings changed;
    changed.width = 123;
    changed.fog = 0.1F;
    changed.background = {1, 2, 3, 0};
    changed.projection = Projection::orthographic;
    changed.lighting.direction = {0.5F, -1.0F, 2.0F};
    changed.palette.nucleotide["A"] = {9, 9, 9, 255};
    changed.styles.resize(1);
    changed.styles[0].select = "chain \"A\"";
    changed.styles[0].base_style = BaseStyle::ladder;
    const std::string changed_json = settings_to_json(changed);
    CHECK_EQUAL(settings_to_json(settings_from_json(changed_json)),
                changed_json, "changed settings survive a round trip");

    const Settings partial = settings_from_json(
        R"({"width": 320, "outline": {"width_pixels": 0},
            "palette": {"nucleotide": {"G": "#00ff00"}},
            "styles": [{"select": "all", "representation": "spheres",
                        "color_scheme": "uniform", "color": "#11223380"}]})");
    CHECK_EQUAL(partial.width, 320, "a given key is read");
    CHECK_EQUAL(partial.height, 600, "an absent key keeps its default");
    CHECK_EQUAL(partial.outline.width_pixels, 0.0F, "nested key");
    CHECK_EQUAL(partial.outline.depth_step, 1.5F,
                "nested sibling keeps default");
    CHECK_EQUAL(int(partial.palette.nucleotide.at("G").green), 255,
                "one base recolored");
    CHECK_EQUAL(partial.palette.nucleotide.size(), 4U,
                "the other bases remain");
    CHECK_EQUAL(partial.styles.size(), 1U, "styles replace the default list");
    CHECK(partial.styles[0].representation == Representation::spheres,
          "enum by name");
    CHECK_EQUAL(int(partial.styles[0].color.alpha), 0x80, "color with alpha");

    CHECK(mentions(error_for(R"({"widht": 3})"), "widht") &&
              mentions(error_for(R"({"widht": 3})"), "width"),
          "an unknown key is named and the valid keys are listed");
    CHECK(mentions(error_for(R"({"lighting": {"ambiant": 1}})"),
                   "lighting.ambiant"),
          "a nested unknown key is named with its path");
    CHECK(mentions(error_for(R"({"styles": [{"representation": "ribbon"}]})"),
                   "cartoon"),
          "a bad choice lists the valid ones");
    CHECK(mentions(error_for(R"({"styles": [{"color": "reddish"}]})"),
                   "styles[0].color"),
          "a bad color is located");
    CHECK(mentions(error_for(R"({"width": 1.5})"), "whole number"),
          "fractional int");
    CHECK(mentions(error_for(R"({"width": "wide"})"), "width"), "wrong kind");
    CHECK(!error_for(R"({"width": 3)").empty(), "malformed JSON");
    CHECK(!error_for("[1]").empty(), "top level must be an object");
}
