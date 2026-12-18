#include "../android/fuse_pvrtc.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

static bool read_dimension(const char *argument, uint32_t &dimension) {
    const char *end = argument + std::strlen(argument);
    const auto parsed = std::from_chars(argument, end, dimension);
    return parsed.ec == std::errc() && parsed.ptr == end && dimension && dimension <= 4096 &&
           !(dimension & (dimension - 1));
}

static bool decode(uint32_t width, uint32_t height, bool single, std::vector<uint8_t> &compressed,
                   std::vector<uint8_t> &rgba) {
    const size_t compressed_size = size_t(std::max(width, uint32_t(8))) * std::max(height, uint32_t(8)) / 2;
    compressed.resize(compressed_size);
    if (std::fread(compressed.data(), 1, compressed.size(), stdin) != compressed.size() ||
        (single && std::fgetc(stdin) != EOF) || std::ferror(stdin)) {
        std::fputs("Unexpected PVRTC1 4 bpp payload length\n", stderr);
        return false;
    }
    rgba.resize(size_t(width) * height * 4);
    if (!nk2_decode_pvrtc(compressed.data(), compressed.size(), false, width, height, rgba.data()) ||
        std::fwrite(rgba.data(), 1, rgba.size(), stdout) != rgba.size() || std::fflush(stdout)) {
        std::fputs("Could not decode or write the PVRTC level\n", stderr);
        return false;
    }
    return true;
}

static uint32_t read_word(const uint8_t *bytes) {
    return uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) | (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
}

static bool valid(uint32_t dimension) {
    return dimension && dimension <= 4096 && !(dimension & (dimension - 1));
}

int main(int argc, char **argv) {
    bool batch = argc == 2 && std::strcmp(argv[1], "--batch") == 0;
    uint32_t width = 0, height = 0;
    if (!batch && (argc != 3 || !read_dimension(argv[1], width) || !read_dimension(argv[2], height))) {
        std::fputs("Usage: decode_pvrtc WIDTH HEIGHT < level.pvrtc > level.rgba (or --batch)\n", stderr);
        return 2;
    }
#ifdef _WIN32
    if (_setmode(_fileno(stdin), _O_BINARY) < 0 || _setmode(_fileno(stdout), _O_BINARY) < 0) {
        std::fputs("Could not enable binary input/output\n", stderr);
        return 1;
    }
#endif
    std::vector<uint8_t> compressed, rgba;
    if (!batch) return decode(width, height, true, compressed, rgba) ? 0 : 1;
    // Each request starts with two little-endian uint32 dimensions, followed
    // by the corresponding PVRTC blocks. Each result is a raw RGBA8 image.
    for (;;) {
        uint8_t header[8];
        size_t bytes = std::fread(header, 1, sizeof(header), stdin);
        if (bytes == 0 && std::feof(stdin)) return 0;
        if (bytes != sizeof(header) || !valid(width = read_word(header)) || !valid(height = read_word(header + 4))) {
            std::fputs("Invalid PVRTC batch header\n", stderr);
            return 1;
        }
        if (!decode(width, height, false, compressed, rgba)) return 1;
    }
}
