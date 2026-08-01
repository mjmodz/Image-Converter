#include "../src/webp_codec.h"

#include <cassert>
#include <filesystem>
#include <iostream>

int main() {
    ImageRGBA source;
    source.width = 4;
    source.height = 3;
    source.pixels = {
        255, 0, 0, 255,      0, 255, 0, 128,      0, 0, 255, 64,       255, 255, 0, 1,
        10, 20, 30, 40,      50, 60, 70, 80,      90, 100, 110, 120,   130, 140, 150, 160,
        1, 2, 3, 4,          5, 6, 7, 8,          200, 210, 220, 230,  250, 240, 230, 220
    };

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "png_dds_converter_webp_test.webp";

    std::wstring error;
    assert(SaveWebP(path, source, error));

    ImageRGBA decoded;
    assert(LoadWebP(path, decoded, error));
    assert(decoded.width == source.width);
    assert(decoded.height == source.height);
    assert(decoded.pixels == source.pixels);

    std::filesystem::remove(path);
    std::cout << "WebP codec test passed\n";
    return 0;
}
