/**
 * @file png.cpp
 * @brief A PNG encoder that stores pixels uncompressed.
 */

#include "rna_render/png.hpp"

#include <algorithm>
#include <array>
#include <string_view>

namespace rna_render {

namespace {

using Bytes = std::vector<std::uint8_t>;

void append_big_endian(Bytes& out, std::uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        out.push_back(
            static_cast<std::uint8_t>(value >> static_cast<unsigned>(shift)));
    }
}

/** CRC-32 as PNG defines it (polynomial 0xEDB88320), over [first, last). */
auto crc32(Bytes::const_iterator first, Bytes::const_iterator last)
    -> std::uint32_t {
    static const std::array<std::uint32_t, 256> table = [] {
        std::array<std::uint32_t, 256> values{};
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int bit = 0; bit < 8; ++bit) {
                c = (c & 1U) != 0 ? 0xEDB88320U ^ (c >> 1U) : c >> 1U;
            }
            values[i] = c;
        }
        return values;
    }();
    std::uint32_t crc = 0xFFFFFFFFU;
    for (auto byte = first; byte != last; ++byte) {
        crc = table[(crc ^ *byte) & 0xFFU] ^ (crc >> 8U);
    }
    return crc ^ 0xFFFFFFFFU;
}

/** Appends one PNG chunk: length, type, data, CRC of type + data. */
void append_chunk(Bytes& out, std::string_view type, const Bytes& data) {
    append_big_endian(out, static_cast<std::uint32_t>(data.size()));
    const std::size_t checked_from = out.size();
    out.insert(out.end(), type.begin(), type.end());
    out.insert(out.end(), data.begin(), data.end());
    append_big_endian(
        out, crc32(out.begin() + static_cast<std::ptrdiff_t>(checked_from),
                   out.end()));
}

/** Each scanline is a filter byte (0 = none) followed by its pixels. */
auto scanlines(const Image& image) -> Bytes {
    const std::size_t row_bytes = static_cast<std::size_t>(image.width) * 4;
    Bytes raw;
    raw.reserve((row_bytes + 1) * image.height);
    for (int row = 0; row < image.height; ++row) {
        raw.push_back(0);
        const auto start =
            image.rgba.begin() + static_cast<std::ptrdiff_t>(row * row_bytes);
        raw.insert(raw.end(), start,
                   start + static_cast<std::ptrdiff_t>(row_bytes));
    }
    return raw;
}

/** Wraps @p raw in a zlib stream made of stored (uncompressed) blocks. */
auto zlib_stored(const Bytes& raw) -> Bytes {
    constexpr std::size_t max_block = 65535;  // limit of a stored block
    Bytes out = {0x78, 0x01};                 // zlib header: deflate, no preset
    std::uint32_t adler_a = 1;
    std::uint32_t adler_b = 0;
    for (std::size_t start = 0; start < raw.size(); start += max_block) {
        const std::size_t size = std::min(max_block, raw.size() - start);
        const bool is_last = start + size == raw.size();
        out.push_back(is_last ? 1 : 0);
        out.push_back(static_cast<std::uint8_t>(size & 0xFFU));
        out.push_back(static_cast<std::uint8_t>(size >> 8U));
        out.push_back(static_cast<std::uint8_t>(~size & 0xFFU));
        out.push_back(static_cast<std::uint8_t>((~size >> 8U) & 0xFFU));
        for (std::size_t i = start; i < start + size; ++i) {
            out.push_back(raw[i]);
            adler_a = (adler_a + raw[i]) % 65521U;
            adler_b = (adler_b + adler_a) % 65521U;
        }
    }
    append_big_endian(out, (adler_b << 16U) | adler_a);
    return out;
}

}  // namespace

auto encode_png(const Image& image) -> Bytes {
    Bytes png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    Bytes header;
    append_big_endian(header, static_cast<std::uint32_t>(image.width));
    append_big_endian(header, static_cast<std::uint32_t>(image.height));
    // 8 bits per channel, color type 6 (RGBA), default compression, filter
    // and interlace methods.
    header.insert(header.end(), {8, 6, 0, 0, 0});
    append_chunk(png, "IHDR", header);
    append_chunk(png, "IDAT", zlib_stored(scanlines(image)));
    append_chunk(png, "IEND", {});
    return png;
}

}  // namespace rna_render
