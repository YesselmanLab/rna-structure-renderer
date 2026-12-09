#pragma once

/**
 * @file png.hpp
 * @brief Writes an image as a PNG file, with no compression library.
 */

#include <cstdint>
#include <vector>

#include "rna_render/renderer.hpp"

namespace rna_render {

/**
 * Encodes @p image as an 8-bit RGBA PNG.
 *
 * The pixel data is stored uncompressed (deflate "stored" blocks), which
 * keeps the core free of zlib: files are about 4 bytes per pixel. Re-save
 * with any image tool when size matters.
 *
 * @param image Image to encode.
 * @return The bytes of the PNG file.
 */
[[nodiscard]] auto encode_png(const Image& image) -> std::vector<std::uint8_t>;

}  // namespace rna_render
