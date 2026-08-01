#include "tga_codec.h"

#include <array>
#include <cstdint>
#include <fstream>
#include <limits>
#include <vector>

namespace {

std::uint16_t ReadLE16(const std::uint8_t* data) {
    return static_cast<std::uint16_t>(data[0]) |
           (static_cast<std::uint16_t>(data[1]) << 8u);
}

bool ReadPixel(std::ifstream& input, std::uint8_t pixelDepth,
               std::array<std::uint8_t, 4>& pixel) {
    if (pixelDepth == 8) {
        std::uint8_t value = 0;
        if (!input.read(reinterpret_cast<char*>(&value), 1)) return false;
        pixel = {value, value, value, 255};
        return true;
    }

    std::array<std::uint8_t, 4> source{};
    const std::streamsize bytes = pixelDepth == 32 ? 4 : 3;
    if (!input.read(reinterpret_cast<char*>(source.data()), bytes)) return false;
    pixel = {source[2], source[1], source[0], pixelDepth == 32 ? source[3] : static_cast<std::uint8_t>(255)};
    return true;
}

void StorePixel(ImageRGBA& image, std::uint32_t sequentialIndex,
                bool topOrigin, bool rightOrigin,
                const std::array<std::uint8_t, 4>& pixel) {
    const std::uint32_t sourceRow = sequentialIndex / image.width;
    const std::uint32_t sourceColumn = sequentialIndex % image.width;
    const std::uint32_t x = rightOrigin ? image.width - 1 - sourceColumn : sourceColumn;
    const std::uint32_t y = topOrigin ? sourceRow : image.height - 1 - sourceRow;
    const std::size_t offset = (static_cast<std::size_t>(y) * image.width + x) * 4;
    image.pixels[offset + 0] = pixel[0];
    image.pixels[offset + 1] = pixel[1];
    image.pixels[offset + 2] = pixel[2];
    image.pixels[offset + 3] = pixel[3];
}

} // namespace

bool LoadTGA(const std::filesystem::path& path, ImageRGBA& image, std::wstring& error) {
    image = {};
    error.clear();

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = L"Could not open TGA file";
        return false;
    }

    std::array<std::uint8_t, 18> header{};
    if (!input.read(reinterpret_cast<char*>(header.data()),
                    static_cast<std::streamsize>(header.size()))) {
        error = L"The TGA header is incomplete";
        return false;
    }

    const std::uint8_t idLength = header[0];
    const std::uint8_t colorMapType = header[1];
    const std::uint8_t imageType = header[2];
    const std::uint16_t width = ReadLE16(header.data() + 12);
    const std::uint16_t height = ReadLE16(header.data() + 14);
    const std::uint8_t pixelDepth = header[16];
    const std::uint8_t descriptor = header[17];

    const bool trueColor = imageType == 2 || imageType == 10;
    const bool grayscale = imageType == 3 || imageType == 11;
    const bool runLengthEncoded = imageType == 10 || imageType == 11;

    if (colorMapType != 0) {
        error = L"Color-mapped TGA files are not supported";
        return false;
    }
    if (!trueColor && !grayscale) {
        error = L"Only true-color and grayscale TGA files are supported";
        return false;
    }
    if ((trueColor && pixelDepth != 24 && pixelDepth != 32) ||
        (grayscale && pixelDepth != 8)) {
        error = L"Unsupported TGA pixel depth";
        return false;
    }
    if (width == 0 || height == 0 || width > 32768 || height > 32768) {
        error = L"Invalid or unsupported TGA dimensions";
        return false;
    }

    if (idLength > 0) {
        input.seekg(idLength, std::ios::cur);
        if (!input) {
            error = L"The TGA image ID is incomplete";
            return false;
        }
    }

    const std::uint64_t pixelCount64 = static_cast<std::uint64_t>(width) * height;
    if (pixelCount64 > std::numeric_limits<std::size_t>::max() / 4) {
        error = L"TGA image is too large";
        return false;
    }

    image.width = width;
    image.height = height;
    image.pixels.resize(static_cast<std::size_t>(pixelCount64) * 4);

    const bool topOrigin = (descriptor & 0x20u) != 0;
    const bool rightOrigin = (descriptor & 0x10u) != 0;
    const std::uint32_t pixelCount = static_cast<std::uint32_t>(pixelCount64);
    std::uint32_t written = 0;

    while (written < pixelCount) {
        std::uint32_t packetLength = 1;
        bool repeatedPacket = false;
        if (runLengthEncoded) {
            std::uint8_t packetHeader = 0;
            if (!input.read(reinterpret_cast<char*>(&packetHeader), 1)) {
                error = L"The TGA RLE stream is incomplete";
                image = {};
                return false;
            }
            repeatedPacket = (packetHeader & 0x80u) != 0;
            packetLength = static_cast<std::uint32_t>(packetHeader & 0x7fu) + 1;
            if (packetLength > pixelCount - written) {
                error = L"The TGA RLE packet exceeds the image size";
                image = {};
                return false;
            }
        }

        if (repeatedPacket) {
            std::array<std::uint8_t, 4> pixel{};
            if (!ReadPixel(input, pixelDepth, pixel)) {
                error = L"The TGA pixel data is incomplete";
                image = {};
                return false;
            }
            for (std::uint32_t index = 0; index < packetLength; ++index) {
                StorePixel(image, written++, topOrigin, rightOrigin, pixel);
            }
            continue;
        }

        for (std::uint32_t index = 0; index < packetLength; ++index) {
            std::array<std::uint8_t, 4> pixel{};
            if (!ReadPixel(input, pixelDepth, pixel)) {
                error = L"The TGA pixel data is incomplete";
                image = {};
                return false;
            }
            StorePixel(image, written++, topOrigin, rightOrigin, pixel);
        }
    }

    return true;
}

bool SaveTGA(const std::filesystem::path& path, const ImageRGBA& image, std::wstring& error) {
    error.clear();
    if (!image.valid()) {
        error = L"Invalid RGBA image";
        return false;
    }
    if (image.width > 65535 || image.height > 65535) {
        error = L"TGA dimensions cannot exceed 65535 pixels";
        return false;
    }

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        error = L"Could not create TGA file";
        return false;
    }

    std::array<std::uint8_t, 18> header{};
    header[2] = 2;
    header[12] = static_cast<std::uint8_t>(image.width & 0xffu);
    header[13] = static_cast<std::uint8_t>((image.width >> 8u) & 0xffu);
    header[14] = static_cast<std::uint8_t>(image.height & 0xffu);
    header[15] = static_cast<std::uint8_t>((image.height >> 8u) & 0xffu);
    header[16] = 32;
    header[17] = 0x28;
    output.write(reinterpret_cast<const char*>(header.data()),
                 static_cast<std::streamsize>(header.size()));

    std::array<std::uint8_t, 4> pixel{};
    for (std::size_t offset = 0; offset < image.pixels.size(); offset += 4) {
        pixel[0] = image.pixels[offset + 2];
        pixel[1] = image.pixels[offset + 1];
        pixel[2] = image.pixels[offset + 0];
        pixel[3] = image.pixels[offset + 3];
        output.write(reinterpret_cast<const char*>(pixel.data()), 4);
        if (!output) {
            error = L"Could not write TGA pixel data";
            output.close();
            std::error_code ignored;
            std::filesystem::remove(path, ignored);
            return false;
        }
    }

    return true;
}
