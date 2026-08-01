#include "dds_codec.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace {

constexpr std::uint32_t DDS_MAGIC = 0x20534444;
constexpr std::uint32_t DDPF_ALPHAPIXELS = 0x00000001;
constexpr std::uint32_t DDPF_FOURCC = 0x00000004;
constexpr std::uint32_t DDPF_RGB = 0x00000040;
constexpr std::uint32_t DDPF_LUMINANCE = 0x00020000;
constexpr std::uint32_t DDSD_PITCH = 0x00000008;

struct DDSInfo {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t pitch = 0;
    std::uint32_t flags = 0;
    std::uint32_t pixelFlags = 0;
    std::array<char, 4> fourCC{};
    std::uint32_t rgbBits = 0;
    std::uint32_t rMask = 0;
    std::uint32_t gMask = 0;
    std::uint32_t bMask = 0;
    std::uint32_t aMask = 0;
    std::uint32_t dxgiFormat = 0;
    std::size_t dataOffset = 128;
};

struct Pixel {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 255;
};

struct RGB {
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
};

std::uint16_t ReadU16(const std::uint8_t* data) {
    return static_cast<std::uint16_t>(data[0]) |
           static_cast<std::uint16_t>(data[1] << 8);
}

std::uint32_t ReadU32(const std::uint8_t* data) {
    return static_cast<std::uint32_t>(data[0]) |
           (static_cast<std::uint32_t>(data[1]) << 8) |
           (static_cast<std::uint32_t>(data[2]) << 16) |
           (static_cast<std::uint32_t>(data[3]) << 24);
}

std::uint64_t ReadU64(const std::uint8_t* data) {
    std::uint64_t value = 0;
    for (int index = 0; index < 8; ++index) {
        value |= static_cast<std::uint64_t>(data[index]) << (index * 8);
    }
    return value;
}

void WriteU16(std::uint8_t* data, std::uint16_t value) {
    data[0] = static_cast<std::uint8_t>(value);
    data[1] = static_cast<std::uint8_t>(value >> 8);
}

void WriteU32(std::uint8_t* data, std::uint32_t value) {
    data[0] = static_cast<std::uint8_t>(value);
    data[1] = static_cast<std::uint8_t>(value >> 8);
    data[2] = static_cast<std::uint8_t>(value >> 16);
    data[3] = static_cast<std::uint8_t>(value >> 24);
}

std::string FourCCString(const std::array<char, 4>& value) {
    return std::string(value.data(), value.size());
}

bool ParseDDS(std::span<const std::uint8_t> data, DDSInfo& info, std::string& error) {
    if (data.size() < 128) {
        error = "file is too small to be a valid DDS";
        return false;
    }
    if (ReadU32(data.data()) != DDS_MAGIC) {
        error = "invalid DDS signature";
        return false;
    }
    if (ReadU32(data.data() + 4) != 124) {
        error = "invalid DDS header";
        return false;
    }
    if (ReadU32(data.data() + 76) != 32) {
        error = "invalid DDS pixel format header";
        return false;
    }

    info.height = ReadU32(data.data() + 12);
    info.width = ReadU32(data.data() + 16);
    if (info.width == 0 || info.height == 0 || info.width > 131072 || info.height > 131072) {
        error = "invalid DDS dimensions";
        return false;
    }

    info.pitch = ReadU32(data.data() + 20);
    info.flags = ReadU32(data.data() + 8);
    info.pixelFlags = ReadU32(data.data() + 80);
    if ((info.pixelFlags & DDPF_FOURCC) != 0) {
        std::memcpy(info.fourCC.data(), data.data() + 84, 4);
    }
    info.rgbBits = ReadU32(data.data() + 88);
    info.rMask = ReadU32(data.data() + 92);
    info.gMask = ReadU32(data.data() + 96);
    info.bMask = ReadU32(data.data() + 100);
    info.aMask = ReadU32(data.data() + 104);

    if (FourCCString(info.fourCC) == "DX10") {
        if (data.size() < 148) {
            error = "missing DDS DX10 header";
            return false;
        }
        info.dxgiFormat = ReadU32(data.data() + 128);
        info.dataOffset = 148;
    }

    if (data.size() <= info.dataOffset) {
        error = "DDS contains no image data";
        return false;
    }
    return true;
}

bool AllocateImage(std::uint32_t width, std::uint32_t height, ImageRGBA& image, std::string& error) {
    const std::uint64_t byteCount = static_cast<std::uint64_t>(width) * height * 4;
    if (byteCount > std::numeric_limits<std::size_t>::max()) {
        error = "image dimensions are too large";
        return false;
    }
    image.width = width;
    image.height = height;
    image.pixels.assign(static_cast<std::size_t>(byteCount), 0);
    return true;
}

void SetPixel(ImageRGBA& image, std::uint32_t x, std::uint32_t y, const Pixel& pixel) {
    const std::size_t offset = (static_cast<std::size_t>(y) * image.width + x) * 4;
    image.pixels[offset + 0] = pixel.r;
    image.pixels[offset + 1] = pixel.g;
    image.pixels[offset + 2] = pixel.b;
    image.pixels[offset + 3] = pixel.a;
}

Pixel GetPixel(const ImageRGBA& image, std::uint32_t x, std::uint32_t y) {
    const std::size_t offset = (static_cast<std::size_t>(y) * image.width + x) * 4;
    return Pixel{
        image.pixels[offset + 0],
        image.pixels[offset + 1],
        image.pixels[offset + 2],
        image.pixels[offset + 3]
    };
}

Pixel RGB565(std::uint16_t value) {
    const std::uint8_t r5 = static_cast<std::uint8_t>((value >> 11) & 0x1f);
    const std::uint8_t g6 = static_cast<std::uint8_t>((value >> 5) & 0x3f);
    const std::uint8_t b5 = static_cast<std::uint8_t>(value & 0x1f);
    return Pixel{
        static_cast<std::uint8_t>((r5 << 3) | (r5 >> 2)),
        static_cast<std::uint8_t>((g6 << 2) | (g6 >> 4)),
        static_cast<std::uint8_t>((b5 << 3) | (b5 >> 2)),
        255
    };
}

Pixel MixColor(const Pixel& first, const Pixel& second, int firstWeight, int secondWeight, int divisor) {
    return Pixel{
        static_cast<std::uint8_t>((first.r * firstWeight + second.r * secondWeight) / divisor),
        static_cast<std::uint8_t>((first.g * firstWeight + second.g * secondWeight) / divisor),
        static_cast<std::uint8_t>((first.b * firstWeight + second.b * secondWeight) / divisor),
        255
    };
}

std::array<Pixel, 16> DecodeColorBlock(const std::uint8_t* block, bool forceFourColors) {
    const std::uint16_t color0 = ReadU16(block);
    const std::uint16_t color1 = ReadU16(block + 2);
    std::array<Pixel, 4> palette{};
    palette[0] = RGB565(color0);
    palette[1] = RGB565(color1);

    if (color0 > color1 || forceFourColors) {
        palette[2] = MixColor(palette[0], palette[1], 2, 1, 3);
        palette[3] = MixColor(palette[0], palette[1], 1, 2, 3);
    } else {
        palette[2] = MixColor(palette[0], palette[1], 1, 1, 2);
        palette[3] = Pixel{0, 0, 0, 0};
    }

    const std::uint32_t indices = ReadU32(block + 4);
    std::array<Pixel, 16> pixels{};
    for (int index = 0; index < 16; ++index) {
        pixels[index] = palette[(indices >> (2 * index)) & 0x03];
    }
    return pixels;
}

std::array<std::uint8_t, 8> AlphaPalette(std::uint8_t alpha0, std::uint8_t alpha1, bool rounded) {
    std::array<std::uint8_t, 8> palette{};
    palette[0] = alpha0;
    palette[1] = alpha1;
    if (alpha0 > alpha1) {
        for (int index = 1; index <= 6; ++index) {
            const int bias = rounded ? 3 : 0;
            palette[index + 1] = static_cast<std::uint8_t>(
                ((7 - index) * static_cast<int>(alpha0) + index * static_cast<int>(alpha1) + bias) / 7);
        }
    } else {
        for (int index = 1; index <= 4; ++index) {
            const int bias = rounded ? 2 : 0;
            palette[index + 1] = static_cast<std::uint8_t>(
                ((5 - index) * static_cast<int>(alpha0) + index * static_cast<int>(alpha1) + bias) / 5);
        }
        palette[6] = 0;
        palette[7] = 255;
    }
    return palette;
}

std::array<std::uint8_t, 16> DecodeAlphaBlock(const std::uint8_t* block) {
    const auto palette = AlphaPalette(block[0], block[1], false);
    std::uint64_t indexBits = 0;
    for (int index = 0; index < 6; ++index) {
        indexBits |= static_cast<std::uint64_t>(block[2 + index]) << (8 * index);
    }

    std::array<std::uint8_t, 16> output{};
    for (int index = 0; index < 16; ++index) {
        output[index] = palette[(indexBits >> (3 * index)) & 0x07];
    }
    return output;
}

template <typename Decoder>
bool DecodeBCColorImage(std::span<const std::uint8_t> data, std::uint32_t width, std::uint32_t height,
                        std::size_t blockSize, Decoder decoder, ImageRGBA& output, std::string& error) {
    const std::uint32_t blockWidth = (width + 3) / 4;
    const std::uint32_t blockHeight = (height + 3) / 4;
    const std::uint64_t required = static_cast<std::uint64_t>(blockWidth) * blockHeight * blockSize;
    if (data.size() < required) {
        error = "DDS compressed image data is truncated";
        return false;
    }
    if (!AllocateImage(width, height, output, error)) {
        return false;
    }

    std::size_t offset = 0;
    for (std::uint32_t blockY = 0; blockY < blockHeight; ++blockY) {
        for (std::uint32_t blockX = 0; blockX < blockWidth; ++blockX) {
            const auto pixels = decoder(data.data() + offset);
            offset += blockSize;
            for (std::uint32_t py = 0; py < 4; ++py) {
                for (std::uint32_t px = 0; px < 4; ++px) {
                    const std::uint32_t x = blockX * 4 + px;
                    const std::uint32_t y = blockY * 4 + py;
                    if (x < width && y < height) {
                        SetPixel(output, x, y, pixels[py * 4 + px]);
                    }
                }
            }
        }
    }
    return true;
}

bool DecodeBC1(std::span<const std::uint8_t> data, std::uint32_t width, std::uint32_t height,
               ImageRGBA& output, std::string& error) {
    return DecodeBCColorImage(data, width, height, 8,
        [](const std::uint8_t* block) { return DecodeColorBlock(block, false); }, output, error);
}

bool DecodeBC2(std::span<const std::uint8_t> data, std::uint32_t width, std::uint32_t height,
               ImageRGBA& output, std::string& error) {
    return DecodeBCColorImage(data, width, height, 16,
        [](const std::uint8_t* block) {
            auto pixels = DecodeColorBlock(block + 8, true);
            const std::uint64_t alphaBits = ReadU64(block);
            for (int index = 0; index < 16; ++index) {
                pixels[index].a = static_cast<std::uint8_t>(((alphaBits >> (4 * index)) & 0x0f) * 17);
            }
            return pixels;
        }, output, error);
}

bool DecodeBC3(std::span<const std::uint8_t> data, std::uint32_t width, std::uint32_t height,
               ImageRGBA& output, std::string& error) {
    return DecodeBCColorImage(data, width, height, 16,
        [](const std::uint8_t* block) {
            auto pixels = DecodeColorBlock(block + 8, true);
            const auto alpha = DecodeAlphaBlock(block);
            for (int index = 0; index < 16; ++index) {
                pixels[index].a = alpha[index];
            }
            return pixels;
        }, output, error);
}

bool DecodeBC4(std::span<const std::uint8_t> data, std::uint32_t width, std::uint32_t height,
               ImageRGBA& output, std::string& error) {
    const std::uint32_t blockWidth = (width + 3) / 4;
    const std::uint32_t blockHeight = (height + 3) / 4;
    const std::uint64_t required = static_cast<std::uint64_t>(blockWidth) * blockHeight * 8;
    if (data.size() < required) {
        error = "DDS BC4 data is truncated";
        return false;
    }
    if (!AllocateImage(width, height, output, error)) {
        return false;
    }

    std::size_t offset = 0;
    for (std::uint32_t blockY = 0; blockY < blockHeight; ++blockY) {
        for (std::uint32_t blockX = 0; blockX < blockWidth; ++blockX) {
            const auto values = DecodeAlphaBlock(data.data() + offset);
            offset += 8;
            for (std::uint32_t py = 0; py < 4; ++py) {
                for (std::uint32_t px = 0; px < 4; ++px) {
                    const std::uint32_t x = blockX * 4 + px;
                    const std::uint32_t y = blockY * 4 + py;
                    if (x < width && y < height) {
                        const std::uint8_t value = values[py * 4 + px];
                        SetPixel(output, x, y, Pixel{value, value, value, 255});
                    }
                }
            }
        }
    }
    return true;
}

bool DecodeBC5(std::span<const std::uint8_t> data, std::uint32_t width, std::uint32_t height,
               ImageRGBA& output, std::string& error) {
    const std::uint32_t blockWidth = (width + 3) / 4;
    const std::uint32_t blockHeight = (height + 3) / 4;
    const std::uint64_t required = static_cast<std::uint64_t>(blockWidth) * blockHeight * 16;
    if (data.size() < required) {
        error = "DDS BC5 data is truncated";
        return false;
    }
    if (!AllocateImage(width, height, output, error)) {
        return false;
    }

    std::size_t offset = 0;
    for (std::uint32_t blockY = 0; blockY < blockHeight; ++blockY) {
        for (std::uint32_t blockX = 0; blockX < blockWidth; ++blockX) {
            const auto red = DecodeAlphaBlock(data.data() + offset);
            const auto green = DecodeAlphaBlock(data.data() + offset + 8);
            offset += 16;
            for (std::uint32_t py = 0; py < 4; ++py) {
                for (std::uint32_t px = 0; px < 4; ++px) {
                    const std::uint32_t x = blockX * 4 + px;
                    const std::uint32_t y = blockY * 4 + py;
                    if (x < width && y < height) {
                        const std::size_t index = py * 4 + px;
                        SetPixel(output, x, y, Pixel{red[index], green[index], 0, 255});
                    }
                }
            }
        }
    }
    return true;
}

enum class PackedLayout { RGBA, BGRA, BGRX, R8, RG8 };

bool DecodePacked(std::span<const std::uint8_t> data, std::uint32_t width, std::uint32_t height,
                  std::uint32_t bytesPerPixel, std::uint32_t pitch, PackedLayout layout,
                  ImageRGBA& output, std::string& error) {
    const std::uint64_t required = static_cast<std::uint64_t>(pitch) * height;
    if (pitch < width * bytesPerPixel || data.size() < required) {
        error = "DDS image data is truncated";
        return false;
    }
    if (!AllocateImage(width, height, output, error)) {
        return false;
    }

    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint8_t* row = data.data() + static_cast<std::size_t>(y) * pitch;
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::uint8_t* source = row + static_cast<std::size_t>(x) * bytesPerPixel;
            Pixel pixel{};
            switch (layout) {
            case PackedLayout::RGBA: pixel = Pixel{source[0], source[1], source[2], source[3]}; break;
            case PackedLayout::BGRA: pixel = Pixel{source[2], source[1], source[0], source[3]}; break;
            case PackedLayout::BGRX: pixel = Pixel{source[2], source[1], source[0], 255}; break;
            case PackedLayout::R8: pixel = Pixel{source[0], source[0], source[0], 255}; break;
            case PackedLayout::RG8: pixel = Pixel{source[0], source[1], 0, 255}; break;
            }
            SetPixel(output, x, y, pixel);
        }
    }
    return true;
}

std::uint8_t ExtractChannel(std::uint32_t pixel, std::uint32_t mask) {
    if (mask == 0) {
        return 0;
    }
    const int shift = std::countr_zero(mask);
    const std::uint32_t value = (pixel & mask) >> shift;
    const int channelBits = std::popcount(mask);
    const std::uint64_t maximum = (std::uint64_t{1} << channelBits) - 1;
    return maximum == 0 ? 0 : static_cast<std::uint8_t>((value * 255 + maximum / 2) / maximum);
}

bool DecodeLegacyRGB(std::span<const std::uint8_t> data, const DDSInfo& info,
                     ImageRGBA& output, std::string& error) {
    if ((info.pixelFlags & (DDPF_RGB | DDPF_LUMINANCE)) == 0) {
        error = "unsupported uncompressed DDS pixel format";
        return false;
    }
    if (info.rgbBits != 8 && info.rgbBits != 16 && info.rgbBits != 24 && info.rgbBits != 32) {
        error = "unsupported " + std::to_string(info.rgbBits) + "-bit DDS image";
        return false;
    }

    const std::uint32_t bytesPerPixel = info.rgbBits / 8;
    const std::uint32_t rowBytes = info.width * bytesPerPixel;
    const std::uint32_t pitch = ((info.flags & DDSD_PITCH) != 0 && info.pitch >= rowBytes)
        ? info.pitch : rowBytes;
    const std::uint64_t required = static_cast<std::uint64_t>(pitch) * info.height;
    if (data.size() < required) {
        error = "DDS image data is truncated";
        return false;
    }
    if (!AllocateImage(info.width, info.height, output, error)) {
        return false;
    }

    const bool luminance = (info.pixelFlags & DDPF_LUMINANCE) != 0;
    const bool hasAlpha = (info.pixelFlags & DDPF_ALPHAPIXELS) != 0 && info.aMask != 0;
    for (std::uint32_t y = 0; y < info.height; ++y) {
        const std::uint8_t* row = data.data() + static_cast<std::size_t>(y) * pitch;
        for (std::uint32_t x = 0; x < info.width; ++x) {
            const std::size_t offset = static_cast<std::size_t>(x) * bytesPerPixel;
            std::uint32_t packed = 0;
            for (std::uint32_t byteIndex = 0; byteIndex < bytesPerPixel; ++byteIndex) {
                packed |= static_cast<std::uint32_t>(row[offset + byteIndex]) << (8 * byteIndex);
            }
            std::uint8_t r = ExtractChannel(packed, info.rMask);
            std::uint8_t g = ExtractChannel(packed, info.gMask);
            std::uint8_t b = ExtractChannel(packed, info.bMask);
            if (luminance) {
                if (info.rMask == 0) {
                    r = static_cast<std::uint8_t>(packed & 0xff);
                }
                g = r;
                b = r;
            }
            const std::uint8_t a = hasAlpha ? ExtractChannel(packed, info.aMask) : 255;
            SetPixel(output, x, y, Pixel{r, g, b, a});
        }
    }
    return true;
}

bool DecodeDX10(std::span<const std::uint8_t> data, const DDSInfo& info,
                ImageRGBA& output, std::string& error) {
    switch (info.dxgiFormat) {
    case 28: case 29:
        return DecodePacked(data, info.width, info.height, 4, info.width * 4, PackedLayout::RGBA, output, error);
    case 87: case 91:
        return DecodePacked(data, info.width, info.height, 4, info.width * 4, PackedLayout::BGRA, output, error);
    case 88:
        return DecodePacked(data, info.width, info.height, 4, info.width * 4, PackedLayout::BGRX, output, error);
    case 61:
        return DecodePacked(data, info.width, info.height, 1, info.width, PackedLayout::R8, output, error);
    case 49:
        return DecodePacked(data, info.width, info.height, 2, info.width * 2, PackedLayout::RG8, output, error);
    case 71: case 72:
        return DecodeBC1(data, info.width, info.height, output, error);
    case 74: case 75:
        return DecodeBC2(data, info.width, info.height, output, error);
    case 77: case 78:
        return DecodeBC3(data, info.width, info.height, output, error);
    case 80:
        return DecodeBC4(data, info.width, info.height, output, error);
    case 83:
        return DecodeBC5(data, info.width, info.height, output, error);
    default:
        error = "unsupported DXGI format " + std::to_string(info.dxgiFormat);
        return false;
    }
}

ImageRGBA ResizeBox(const ImageRGBA& source, std::uint32_t width, std::uint32_t height) {
    ImageRGBA output;
    output.width = width;
    output.height = height;
    output.pixels.resize(static_cast<std::size_t>(width) * height * 4);

    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint32_t y0 = y * source.height / height;
        std::uint32_t y1 = (y + 1) * source.height / height;
        if (y1 <= y0) y1 = y0 + 1;
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::uint32_t x0 = x * source.width / width;
            std::uint32_t x1 = (x + 1) * source.width / width;
            if (x1 <= x0) x1 = x0 + 1;

            std::uint64_t red = 0, green = 0, blue = 0, alpha = 0, count = 0;
            for (std::uint32_t sy = y0; sy < y1; ++sy) {
                for (std::uint32_t sx = x0; sx < x1; ++sx) {
                    const Pixel pixel = GetPixel(source, sx, sy);
                    red += pixel.r;
                    green += pixel.g;
                    blue += pixel.b;
                    alpha += pixel.a;
                    ++count;
                }
            }
            SetPixel(output, x, y, Pixel{
                static_cast<std::uint8_t>((red + count / 2) / count),
                static_cast<std::uint8_t>((green + count / 2) / count),
                static_cast<std::uint8_t>((blue + count / 2) / count),
                static_cast<std::uint8_t>((alpha + count / 2) / count)
            });
        }
    }
    return output;
}

std::vector<ImageRGBA> BuildMipmaps(const ImageRGBA& base) {
    std::vector<ImageRGBA> levels;
    levels.push_back(base);
    while (levels.back().width > 1 || levels.back().height > 1) {
        const std::uint32_t nextWidth = std::max<std::uint32_t>(1, levels.back().width / 2);
        const std::uint32_t nextHeight = std::max<std::uint32_t>(1, levels.back().height / 2);
        levels.push_back(ResizeBox(levels.back(), nextWidth, nextHeight));
    }
    return levels;
}

void EncodeAlphaBlock(std::uint8_t* output, const std::array<Pixel, 16>& pixels) {
    std::uint8_t minimum = 255;
    std::uint8_t maximum = 0;
    for (const Pixel& pixel : pixels) {
        minimum = std::min(minimum, pixel.a);
        maximum = std::max(maximum, pixel.a);
    }

    output[0] = maximum;
    output[1] = minimum;
    const auto palette = AlphaPalette(maximum, minimum, true);
    std::uint64_t packed = 0;
    for (int index = 0; index < 16; ++index) {
        int best = 0;
        int bestDistance = std::numeric_limits<int>::max();
        for (int candidate = 0; candidate < 8; ++candidate) {
            const int difference = static_cast<int>(pixels[index].a) - palette[candidate];
            const int distance = difference * difference;
            if (distance < bestDistance) {
                bestDistance = distance;
                best = candidate;
            }
        }
        packed |= static_cast<std::uint64_t>(best & 7) << (3 * index);
    }
    for (int index = 0; index < 6; ++index) {
        output[2 + index] = static_cast<std::uint8_t>(packed >> (8 * index));
    }
}

RGB Unpack565(std::uint16_t value) {
    const int red = (value >> 11) & 31;
    const int green = (value >> 5) & 63;
    const int blue = value & 31;
    return RGB{
        static_cast<double>((red << 3) | (red >> 2)),
        static_cast<double>((green << 2) | (green >> 4)),
        static_cast<double>((blue << 3) | (blue >> 2))
    };
}

std::uint16_t Quantize565(const RGB& value) {
    const int red = std::clamp(static_cast<int>(std::lround(value.r * 31.0 / 255.0)), 0, 31);
    const int green = std::clamp(static_cast<int>(std::lround(value.g * 63.0 / 255.0)), 0, 63);
    const int blue = std::clamp(static_cast<int>(std::lround(value.b * 31.0 / 255.0)), 0, 31);
    return static_cast<std::uint16_t>((red << 11) | (green << 5) | blue);
}

std::pair<std::uint16_t, std::uint16_t> ForceFourColorOrder(std::uint16_t color0, std::uint16_t color1) {
    if (color0 < color1) std::swap(color0, color1);
    if (color0 == color1) {
        if (color0 < 0xffff) ++color0;
        else if (color1 > 0) --color1;
    }
    return {color0, color1};
}

std::array<RGB, 4> ColorPalette(std::uint16_t color0, std::uint16_t color1) {
    const RGB first = Unpack565(color0);
    const RGB second = Unpack565(color1);
    return std::array<RGB, 4>{
        first,
        second,
        RGB{(2 * first.r + second.r) / 3, (2 * first.g + second.g) / 3, (2 * first.b + second.b) / 3},
        RGB{(first.r + 2 * second.r) / 3, (first.g + 2 * second.g) / 3, (first.b + 2 * second.b) / 3}
    };
}

std::array<std::uint8_t, 16> ChooseColorIndices(const std::array<Pixel, 16>& pixels,
                                                 const std::array<RGB, 4>& palette) {
    std::array<std::uint8_t, 16> indices{};
    for (int index = 0; index < 16; ++index) {
        int best = 0;
        double bestDistance = std::numeric_limits<double>::infinity();
        for (int candidate = 0; candidate < 4; ++candidate) {
            const double red = pixels[index].r - palette[candidate].r;
            const double green = pixels[index].g - palette[candidate].g;
            const double blue = pixels[index].b - palette[candidate].b;
            const double distance = red * red + green * green + blue * blue;
            if (distance < bestDistance) {
                bestDistance = distance;
                best = candidate;
            }
        }
        indices[index] = static_cast<std::uint8_t>(best);
    }
    return indices;
}

std::pair<RGB, RGB> InitialEndpoints(const std::array<Pixel, 16>& pixels) {
    RGB mean{};
    for (const Pixel& pixel : pixels) {
        mean.r += pixel.r;
        mean.g += pixel.g;
        mean.b += pixel.b;
    }
    mean.r /= 16;
    mean.g /= 16;
    mean.b /= 16;

    double covariance[3][3]{};
    for (const Pixel& pixel : pixels) {
        const double values[3] = {pixel.r - mean.r, pixel.g - mean.g, pixel.b - mean.b};
        for (int row = 0; row < 3; ++row) {
            for (int column = 0; column < 3; ++column) {
                covariance[row][column] += values[row] * values[column];
            }
        }
    }

    std::array<double, 3> axis{1, 1, 1};
    for (int iteration = 0; iteration < 8; ++iteration) {
        std::array<double, 3> next{
            covariance[0][0] * axis[0] + covariance[0][1] * axis[1] + covariance[0][2] * axis[2],
            covariance[1][0] * axis[0] + covariance[1][1] * axis[1] + covariance[1][2] * axis[2],
            covariance[2][0] * axis[0] + covariance[2][1] * axis[1] + covariance[2][2] * axis[2]
        };
        const double length = std::sqrt(next[0] * next[0] + next[1] * next[1] + next[2] * next[2]);
        if (length < 1e-9) break;
        axis = {next[0] / length, next[1] / length, next[2] / length};
    }

    double minimumProjection = std::numeric_limits<double>::infinity();
    double maximumProjection = -std::numeric_limits<double>::infinity();
    RGB minimum = mean;
    RGB maximum = mean;
    for (const Pixel& pixel : pixels) {
        const RGB value{static_cast<double>(pixel.r), static_cast<double>(pixel.g), static_cast<double>(pixel.b)};
        const double projection = value.r * axis[0] + value.g * axis[1] + value.b * axis[2];
        if (projection < minimumProjection) {
            minimumProjection = projection;
            minimum = value;
        }
        if (projection > maximumProjection) {
            maximumProjection = projection;
            maximum = value;
        }
    }
    return {maximum, minimum};
}

bool RefineEndpoints(const std::array<Pixel, 16>& pixels, const std::array<std::uint8_t, 16>& indices,
                     RGB& firstOutput, RGB& secondOutput) {
    constexpr double weights[4][2] = {{1, 0}, {0, 1}, {2.0 / 3.0, 1.0 / 3.0}, {1.0 / 3.0, 2.0 / 3.0}};
    double aa = 0, ab = 0, bb = 0;
    double ar = 0, ag = 0, aBlue = 0;
    double br = 0, bg = 0, bBlue = 0;

    for (int index = 0; index < 16; ++index) {
        const double first = weights[indices[index]][0];
        const double second = weights[indices[index]][1];
        aa += first * first;
        ab += first * second;
        bb += second * second;
        ar += first * pixels[index].r;
        ag += first * pixels[index].g;
        aBlue += first * pixels[index].b;
        br += second * pixels[index].r;
        bg += second * pixels[index].g;
        bBlue += second * pixels[index].b;
    }

    const double determinant = aa * bb - ab * ab;
    if (std::abs(determinant) < 1e-9) return false;
    const auto solve = [aa, ab, bb, determinant](double first, double second) {
        return std::pair<double, double>{
            (first * bb - second * ab) / determinant,
            (second * aa - first * ab) / determinant
        };
    };
    const auto red = solve(ar, br);
    const auto green = solve(ag, bg);
    const auto blue = solve(aBlue, bBlue);
    firstOutput = RGB{std::clamp(red.first, 0.0, 255.0), std::clamp(green.first, 0.0, 255.0), std::clamp(blue.first, 0.0, 255.0)};
    secondOutput = RGB{std::clamp(red.second, 0.0, 255.0), std::clamp(green.second, 0.0, 255.0), std::clamp(blue.second, 0.0, 255.0)};
    return true;
}

void EncodeColorBlock(std::uint8_t* output, const std::array<Pixel, 16>& pixels) {
    auto endpoints = InitialEndpoints(pixels);
    auto ordered = ForceFourColorOrder(Quantize565(endpoints.first), Quantize565(endpoints.second));
    std::uint16_t color0 = ordered.first;
    std::uint16_t color1 = ordered.second;

    for (int iteration = 0; iteration < 3; ++iteration) {
        const auto palette = ColorPalette(color0, color1);
        const auto indices = ChooseColorIndices(pixels, palette);
        RGB refined0{}, refined1{};
        if (!RefineEndpoints(pixels, indices, refined0, refined1)) break;
        const auto next = ForceFourColorOrder(Quantize565(refined0), Quantize565(refined1));
        if (next.first == color0 && next.second == color1) break;
        color0 = next.first;
        color1 = next.second;
    }

    const auto indices = ChooseColorIndices(pixels, ColorPalette(color0, color1));
    WriteU16(output, color0);
    WriteU16(output + 2, color1);
    std::uint32_t packed = 0;
    for (int index = 0; index < 16; ++index) {
        packed |= static_cast<std::uint32_t>(indices[index] & 3) << (2 * index);
    }
    WriteU32(output + 4, packed);
}

std::vector<std::uint8_t> EncodeLevelBC3(const ImageRGBA& image) {
    const std::uint32_t blocksX = (image.width + 3) / 4;
    const std::uint32_t blocksY = (image.height + 3) / 4;
    std::vector<std::uint8_t> output(static_cast<std::size_t>(blocksX) * blocksY * 16);
    std::size_t offset = 0;

    for (std::uint32_t blockY = 0; blockY < blocksY; ++blockY) {
        for (std::uint32_t blockX = 0; blockX < blocksX; ++blockX) {
            std::array<Pixel, 16> pixels{};
            for (std::uint32_t y = 0; y < 4; ++y) {
                const std::uint32_t sy = std::min(blockY * 4 + y, image.height - 1);
                for (std::uint32_t x = 0; x < 4; ++x) {
                    const std::uint32_t sx = std::min(blockX * 4 + x, image.width - 1);
                    pixels[y * 4 + x] = GetPixel(image, sx, sy);
                }
            }
            EncodeAlphaBlock(output.data() + offset, pixels);
            EncodeColorBlock(output.data() + offset + 8, pixels);
            offset += 16;
        }
    }
    return output;
}

} // namespace

bool DecodeDDS(std::span<const std::uint8_t> data, ImageRGBA& output, std::string& error) {
    output = {};
    error.clear();
    DDSInfo info;
    if (!ParseDDS(data, info, error)) {
        return false;
    }
    const std::span<const std::uint8_t> payload = data.subspan(info.dataOffset);
    const std::string fourCC = FourCCString(info.fourCC);

    if (fourCC == "DXT1") return DecodeBC1(payload, info.width, info.height, output, error);
    if (fourCC == "DXT3") return DecodeBC2(payload, info.width, info.height, output, error);
    if (fourCC == "DXT5") return DecodeBC3(payload, info.width, info.height, output, error);
    if (fourCC == "ATI1" || fourCC == "BC4U") return DecodeBC4(payload, info.width, info.height, output, error);
    if (fourCC == "ATI2" || fourCC == "BC5U") return DecodeBC5(payload, info.width, info.height, output, error);
    if (fourCC == "DX10") return DecodeDX10(payload, info, output, error);
    if (fourCC == std::string(4, '\0')) return DecodeLegacyRGB(payload, info, output, error);

    error = "unsupported DDS format \"" + fourCC + "\"";
    return false;
}

bool EncodeDDSBC3(const ImageRGBA& image, std::vector<std::uint8_t>& output, std::string& error) {
    output.clear();
    error.clear();
    if (!image.valid()) {
        error = "invalid RGBA image";
        return false;
    }
    if (image.width > 32768 || image.height > 32768) {
        error = "image dimensions are too large";
        return false;
    }

    const std::vector<ImageRGBA> levels = BuildMipmaps(image);
    std::size_t total = 128;
    for (const ImageRGBA& level : levels) {
        total += static_cast<std::size_t>((level.width + 3) / 4) * ((level.height + 3) / 4) * 16;
    }
    output.assign(total, 0);

    std::memcpy(output.data(), "DDS ", 4);
    WriteU32(output.data() + 4, 124);
    WriteU32(output.data() + 8, 0x000A1007);
    WriteU32(output.data() + 12, image.height);
    WriteU32(output.data() + 16, image.width);
    const std::uint32_t topSize = ((image.width + 3) / 4) * ((image.height + 3) / 4) * 16;
    WriteU32(output.data() + 20, topSize);
    WriteU32(output.data() + 28, static_cast<std::uint32_t>(levels.size()));
    WriteU32(output.data() + 76, 32);
    WriteU32(output.data() + 80, DDPF_FOURCC);
    std::memcpy(output.data() + 84, "DXT5", 4);
    std::uint32_t caps = 0x00001000;
    if (levels.size() > 1) caps |= 0x00000008 | 0x00400000;
    WriteU32(output.data() + 108, caps);

    std::size_t offset = 128;
    for (const ImageRGBA& level : levels) {
        const std::vector<std::uint8_t> encoded = EncodeLevelBC3(level);
        std::memcpy(output.data() + offset, encoded.data(), encoded.size());
        offset += encoded.size();
    }
    return true;
}
