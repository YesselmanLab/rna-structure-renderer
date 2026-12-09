/**
 * @file main.cpp
 * @brief Command-line tool: render a PDB or mmCIF file to a PNG.
 */

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "rna_render/png.hpp"
#include "rna_render/viewer.hpp"

namespace {

constexpr const char* usage =
    "usage: rna-structure-renderer STRUCTURE [options]\n"
    "       rna-structure-renderer --print-default-settings\n"
    "\n"
    "  STRUCTURE              a PDB or mmCIF file\n"
    "  -o, --output FILE      PNG to write (default: structure.png)\n"
    "  -s, --settings FILE    JSON settings; any subset of the defaults\n"
    "  -r, --rotate X,Y,Z     degrees about the screen x, y and z axes\n"
    "  -z, --zoom FACTOR      magnification (default 1 = whole structure)\n"
    "  -c, --command TEXT     PyMOL-style commands, run after the settings,\n"
    "                         such as 'as sticks; color red, resi 5-9'\n"
    "  --benchmark FRAMES     render FRAMES turning views; print the timings\n"
    "  --print-default-settings   print every setting with its default\n";

/** What the command line asked for. */
struct Options {
    std::string structure_path;
    std::string output_path = "structure.png";
    std::string settings_path;
    std::string commands;
    float rotate_x = 0.0F, rotate_y = 0.0F, rotate_z = 0.0F;
    float zoom = 1.0F;
    int benchmark_frames = 0;
};

auto read_file(const std::string& path) -> std::string {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("cannot read " + path);
    return {std::istreambuf_iterator<char>(file),
            std::istreambuf_iterator<char>()};
}

auto parse_options(const std::vector<std::string>& arguments) -> Options {
    Options options;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string& argument = arguments[i];
        const auto value = [&]() -> const std::string& {
            if (i + 1 == arguments.size()) {
                throw std::invalid_argument(argument + " needs a value");
            }
            return arguments[++i];
        };
        if (argument == "-o" || argument == "--output") {
            options.output_path = value();
        } else if (argument == "-s" || argument == "--settings") {
            options.settings_path = value();
        } else if (argument == "-c" || argument == "--command") {
            options.commands += value() + "\n";
        } else if (argument == "-z" || argument == "--zoom") {
            options.zoom = std::stof(value());
        } else if (argument == "--benchmark") {
            options.benchmark_frames = std::stoi(value());
        } else if (argument == "-r" || argument == "--rotate") {
            if (std::sscanf(value().c_str(), "%f,%f,%f", &options.rotate_x,
                            &options.rotate_y, &options.rotate_z) != 3) {
                throw std::invalid_argument(
                    "--rotate needs X,Y,Z, such as 0,90,0");
            }
        } else if (argument.rfind('-', 0) == 0) {
            throw std::invalid_argument("unknown option " + argument);
        } else {
            options.structure_path = argument;
        }
    }
    if (options.structure_path.empty()) {
        throw std::invalid_argument("no structure file given");
    }
    return options;
}

auto milliseconds_since(std::chrono::steady_clock::time_point start) -> double {
    return std::chrono::duration<double, std::milli>(
               std::chrono::steady_clock::now() - start)
        .count();
}

/** Times loading, the first frame (which builds the scene) and later frames. */
void run_benchmark(const Options& options) {
    rna_render::Viewer viewer;
    const std::string text = read_file(options.structure_path);
    auto start = std::chrono::steady_clock::now();
    viewer.load_structure(text);
    std::cout << "parse and find bonds: " << milliseconds_since(start)
              << " ms (" << viewer.structure().atoms.size() << " atoms)\n";
    if (!options.settings_path.empty()) {
        viewer.set_settings_json(read_file(options.settings_path));
    }
    start = std::chrono::steady_clock::now();
    (void)viewer.render();
    std::cout << "build scene + first frame: " << milliseconds_since(start)
              << " ms\n";
    for (const auto quality :
         {rna_render::RenderQuality::full, rna_render::RenderQuality::fast}) {
        start = std::chrono::steady_clock::now();
        for (int frame = 0; frame < options.benchmark_frames; ++frame) {
            viewer.rotate(0.0F, 5.0F, 0.0F);
            (void)viewer.render(quality);
        }
        std::cout << (quality == rna_render::RenderQuality::full ? "full"
                                                                 : "fast")
                  << " frame: "
                  << milliseconds_since(start) / options.benchmark_frames
                  << " ms\n";
    }
}

void render_to_file(const Options& options) {
    rna_render::Viewer viewer;
    viewer.load_structure(read_file(options.structure_path));
    if (!options.settings_path.empty()) {
        viewer.set_settings_json(read_file(options.settings_path));
    }
    std::cout << viewer.run(options.commands);
    viewer.rotate(options.rotate_x, options.rotate_y, options.rotate_z);
    viewer.zoom(options.zoom);
    const std::vector<std::uint8_t> png =
        rna_render::encode_png(viewer.render());
    std::ofstream file(options.output_path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(png.data()),
               static_cast<std::streamsize>(png.size()));
    if (!file) throw std::runtime_error("cannot write " + options.output_path);
    std::cout << "wrote " << options.output_path << "\n";
}

}  // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> arguments(argv + 1, argv + argc);
    try {
        if (arguments.empty() || arguments[0] == "-h" ||
            arguments[0] == "--help") {
            std::cout << usage;
            return arguments.empty() ? 2 : 0;
        }
        if (arguments[0] == "--print-default-settings") {
            std::cout << rna_render::settings_to_json(rna_render::Settings{});
            return 0;
        }
        const Options options = parse_options(arguments);
        if (options.benchmark_frames > 0) {
            run_benchmark(options);
        } else {
            render_to_file(options);
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << "\n\n" << usage;
        return 2;
    }
}
