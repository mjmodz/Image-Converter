#include "../src/avif_codec.h"

#include <filesystem>
#include <iostream>

int main() {
    ImageRGBA source;
    source.width = 8;
    source.height = 8;
    source.pixels.resize(static_cast<std::size_t>(source.width) * source.height * 4);

    for (std::uint32_t y = 0; y < source.height; ++y) {
        for (std::uint32_t x = 0; x < source.width; ++x) {
            const std::size_t offset = (static_cast<std::size_t>(y) * source.width + x) * 4;
            source.pixels[offset + 0] = static_cast<std::uint8_t>(x * 31);
            source.pixels[offset + 1] = static_cast<std::uint8_t>(y * 29);
            source.pixels[offset + 2] = static_cast<std::uint8_t>((x * 17 + y * 13) & 0xff);
            source.pixels[offset + 3] = static_cast<std::uint8_t>((x + y) * 16);
        }
    }

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "png_dds_converter_avif_test.avif";

    std::wstring error;
    if (!SaveAVIF(path, source, error)) {
        std::wcerr << L"SaveAVIF failed: " << error << L'\n';
        return 1;
    }

    ImageRGBA decoded;
    if (!LoadAVIF(path, decoded, error)) {
        std::wcerr << L"LoadAVIF failed: " << error << L'\n';
        std::filesystem::remove(path);
        return 1;
    }
    std::filesystem::remove(path);

    if (decoded.width != source.width || decoded.height != source.height) {
        std::cerr << "AVIF dimensions changed\n";
        return 1;
    }
    if (decoded.pixels != source.pixels) {
        std::cerr << "Lossless AVIF round trip changed pixels\n";
        return 1;
    }

    std::cout << "AVIF lossless round-trip test passed\n";
    return 0;
}
