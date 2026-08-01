#include "iwi_codec.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <array>
#include <span>
#include <string>
#include <vector>

namespace {

ImageRGBA MakeImage() {
    ImageRGBA image;
    image.width = 13;
    image.height = 9;
    image.pixels.resize(static_cast<std::size_t>(image.width) * image.height * 4);
    for (std::uint32_t y = 0; y < image.height; ++y) {
        for (std::uint32_t x = 0; x < image.width; ++x) {
            const std::size_t index = (static_cast<std::size_t>(y) * image.width + x) * 4;
            image.pixels[index + 0] = static_cast<std::uint8_t>((x * 19 + y * 3) & 0xFF);
            image.pixels[index + 1] = static_cast<std::uint8_t>((x * 5 + y * 23) & 0xFF);
            image.pixels[index + 2] = static_cast<std::uint8_t>((x * 11 + y * 7) & 0xFF);
            image.pixels[index + 3] = static_cast<std::uint8_t>(40 + ((x + y) * 13) % 216);
        }
    }
    return image;
}

std::uint32_t ReadU32(const std::uint8_t* bytes) {
    return static_cast<std::uint32_t>(bytes[0]) |
           (static_cast<std::uint32_t>(bytes[1]) << 8) |
           (static_cast<std::uint32_t>(bytes[2]) << 16) |
           (static_cast<std::uint32_t>(bytes[3]) << 24);
}


void WriteU16(std::uint8_t* bytes, std::uint16_t value) {
    bytes[0] = static_cast<std::uint8_t>(value & 0xFF);
    bytes[1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
}

void WriteU32(std::uint8_t* bytes, std::uint32_t value) {
    bytes[0] = static_cast<std::uint8_t>(value & 0xFF);
    bytes[1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    bytes[2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    bytes[3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
}

std::uint8_t ExpectedVersion(IwiGame game) {
    switch (game) {
        case IwiGame::IW3: return 6;
        case IwiGame::IW4:
        case IwiGame::IW5: return 8;
        case IwiGame::T5: return 13;
        case IwiGame::T6: return 27;
    }
    return 0;
}

void TestRoundTrip(IwiGame game) {
    const ImageRGBA source = MakeImage();
    std::vector<std::uint8_t> encoded;
    std::string error;
    assert(EncodeIWIBC3(source, game, encoded, error));
    assert(encoded.size() > 64);
    assert(encoded[0] == 'I' && encoded[1] == 'W' && encoded[2] == 'i');
    assert(encoded[3] == ExpectedVersion(game));
    assert(encoded[3] == 8 ? encoded[8] == 0x0D : encoded[4] == 0x0D);

    const std::size_t headerSize = encoded[3] == 6 ? 28 :
                                   encoded[3] == 8 ? 32 :
                                   encoded[3] == 13 ? 48 : 64;
    const std::size_t picmipOffset = encoded[3] == 6 ? 12 :
                                      encoded[3] == 8 ? 16 :
                                      encoded[3] == 13 ? 16 : 32;
    assert(encoded.size() == headerSize + 256);
    assert(ReadU32(encoded.data() + picmipOffset + 3 * 4) == headerSize + 16);
    assert(ReadU32(encoded.data() + picmipOffset + 2 * 4) == headerSize + 32);
    assert(ReadU32(encoded.data() + picmipOffset + 1 * 4) == headerSize + 64);
    assert(ReadU32(encoded.data() + picmipOffset + 0 * 4) == headerSize + 256);

    ImageRGBA decoded;
    assert(DecodeIWI(encoded, decoded, error));
    assert(decoded.width == source.width);
    assert(decoded.height == source.height);
    assert(decoded.pixels.size() == source.pixels.size());

    std::uint64_t totalError = 0;
    for (std::size_t i = 0; i < source.pixels.size(); ++i) {
        totalError += static_cast<std::uint64_t>(std::abs(
            static_cast<int>(source.pixels[i]) - static_cast<int>(decoded.pixels[i])));
    }
    const double averageError = static_cast<double>(totalError) / source.pixels.size();
    assert(averageError < 24.0);
}


void TestUncompressedIwi27() {
    std::vector<std::uint8_t> data(64 + 8, 0);
    data[0] = 'I'; data[1] = 'W'; data[2] = 'i'; data[3] = 27;
    data[4] = 1;
    data[5] = 1u << 1;
    WriteU16(data.data() + 6, 2);
    WriteU16(data.data() + 8, 1);
    WriteU16(data.data() + 10, 1);
    WriteU32(data.data() + 32, static_cast<std::uint32_t>(data.size()));
    const std::array<std::uint8_t, 8> rgba{10, 20, 30, 40, 50, 60, 70, 80};
    std::copy(rgba.begin(), rgba.end(), data.begin() + 64);

    ImageRGBA decoded;
    std::string error;
    assert(DecodeIWI(data, decoded, error));
    assert(decoded.width == 2 && decoded.height == 1);
    assert(std::equal(rgba.begin(), rgba.end(), decoded.pixels.begin()));
}

void TestUncompressedIwi6Bgra() {
    std::vector<std::uint8_t> data(28 + 4, 0);
    data[0] = 'I'; data[1] = 'W'; data[2] = 'i'; data[3] = 6;
    data[4] = 1;
    data[5] = 1u << 1;
    WriteU16(data.data() + 6, 1);
    WriteU16(data.data() + 8, 1);
    WriteU16(data.data() + 10, 1);
    WriteU32(data.data() + 12, static_cast<std::uint32_t>(data.size()));
    data[28] = 30; data[29] = 20; data[30] = 10; data[31] = 40;

    ImageRGBA decoded;
    std::string error;
    assert(DecodeIWI(data, decoded, error));
    const std::array<std::uint8_t, 4> rgba{10, 20, 30, 40};
    assert(std::equal(rgba.begin(), rgba.end(), decoded.pixels.begin()));
}

void TestTruncatedRejected() {
    const ImageRGBA source = MakeImage();
    std::vector<std::uint8_t> encoded;
    std::string error;
    assert(EncodeIWIBC3(source, IwiGame::T6, encoded, error));
    encoded.resize(encoded.size() - 17);
    ImageRGBA decoded;
    assert(!DecodeIWI(encoded, decoded, error));
}

} // namespace

int main() {
    TestRoundTrip(IwiGame::IW3);
    TestRoundTrip(IwiGame::IW4);
    TestRoundTrip(IwiGame::IW5);
    TestRoundTrip(IwiGame::T5);
    TestRoundTrip(IwiGame::T6);
    TestUncompressedIwi27();
    TestUncompressedIwi6Bgra();
    TestTruncatedRejected();
    std::cout << "IWI codec tests passed\n";
    return 0;
}
