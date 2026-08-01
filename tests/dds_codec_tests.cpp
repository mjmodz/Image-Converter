#include "dds_codec.h"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace {

std::uint32_t ReadU32(const std::uint8_t* data) {
    return static_cast<std::uint32_t>(data[0]) |
           (static_cast<std::uint32_t>(data[1]) << 8) |
           (static_cast<std::uint32_t>(data[2]) << 16) |
           (static_cast<std::uint32_t>(data[3]) << 24);
}

bool RoundTripTest() {
    ImageRGBA source;
    source.width = 19;
    source.height = 11;
    source.pixels.resize(static_cast<std::size_t>(source.width) * source.height * 4);

    for (std::uint32_t y = 0; y < source.height; ++y) {
        for (std::uint32_t x = 0; x < source.width; ++x) {
            const std::size_t offset = (static_cast<std::size_t>(y) * source.width + x) * 4;
            source.pixels[offset + 0] = static_cast<std::uint8_t>((x * 255) / (source.width - 1));
            source.pixels[offset + 1] = static_cast<std::uint8_t>((y * 255) / (source.height - 1));
            source.pixels[offset + 2] = static_cast<std::uint8_t>((x * 17 + y * 29) & 0xff);
            source.pixels[offset + 3] = static_cast<std::uint8_t>((x * 13 + y * 7) & 0xff);
        }
    }

    std::vector<std::uint8_t> dds;
    std::string error;
    if (!EncodeDDSBC3(source, dds, error)) {
        std::cerr << "Encode failed: " << error << '\n';
        return false;
    }
    if (dds.size() <= 128 || ReadU32(dds.data()) != 0x20534444 || ReadU32(dds.data() + 28) != 5) {
        std::cerr << "DDS header validation failed\n";
        return false;
    }

    ImageRGBA decoded;
    if (!DecodeDDS(dds, decoded, error)) {
        std::cerr << "Decode failed: " << error << '\n';
        return false;
    }
    if (decoded.width != source.width || decoded.height != source.height || !decoded.valid()) {
        std::cerr << "Decoded dimensions do not match\n";
        return false;
    }

    double colorError = 0.0;
    double alphaError = 0.0;
    const std::size_t pixelCount = static_cast<std::size_t>(source.width) * source.height;
    for (std::size_t index = 0; index < pixelCount; ++index) {
        const std::size_t offset = index * 4;
        colorError += std::abs(static_cast<int>(source.pixels[offset + 0]) - decoded.pixels[offset + 0]);
        colorError += std::abs(static_cast<int>(source.pixels[offset + 1]) - decoded.pixels[offset + 1]);
        colorError += std::abs(static_cast<int>(source.pixels[offset + 2]) - decoded.pixels[offset + 2]);
        alphaError += std::abs(static_cast<int>(source.pixels[offset + 3]) - decoded.pixels[offset + 3]);
    }
    colorError /= pixelCount * 3.0;
    alphaError /= pixelCount;
    if (colorError > 35.0 || alphaError > 12.0) {
        std::cerr << "Compression error too high: RGB=" << colorError << " A=" << alphaError << '\n';
        return false;
    }
    return true;
}

bool TruncatedInputTest() {
    const std::vector<std::uint8_t> data(64, 0);
    ImageRGBA image;
    std::string error;
    if (DecodeDDS(data, image, error)) {
        std::cerr << "Truncated DDS was accepted\n";
        return false;
    }
    return !error.empty();
}

} // namespace

int main() {
    if (!RoundTripTest()) return 1;
    if (!TruncatedInputTest()) return 1;
    std::cout << "DDS codec tests passed\n";
    return 0;
}
