#include "../src/tga_codec.h"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

int main() {
    ImageRGBA source;
    source.width = 3;
    source.height = 2;
    source.pixels = {
        255, 0, 0, 255,    0, 255, 0, 128,    0, 0, 255, 64,
        1, 2, 3, 4,        10, 20, 30, 40,    200, 210, 220, 230
    };

    const std::filesystem::path path = std::filesystem::temp_directory_path() / "png_dds_converter_tga_test.tga";
    std::wstring error;
    assert(SaveTGA(path, source, error));

    ImageRGBA decoded;
    assert(LoadTGA(path, decoded, error));
    assert(decoded.width == source.width);
    assert(decoded.height == source.height);
    assert(decoded.pixels == source.pixels);

    std::filesystem::remove(path);
    std::cout << "TGA codec test passed\n";
    return 0;
}
