#include "iwi_codec.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <string>
#include <vector>

// IWI version/header behavior is based on OpenAssetTools 0.31.0 (GPL-3.0).
// This implementation is adapted to ImageConverter's 8-bit RGBA and BC3 pipeline.

namespace {

constexpr std::size_t kDdsHeaderSize = 128;
constexpr std::uint8_t kFormatBitmapRgba = 0x01;
constexpr std::uint8_t kFormatBitmapRgb = 0x02;
constexpr std::uint8_t kFormatBitmapLuminanceAlpha = 0x03;
constexpr std::uint8_t kFormatBitmapLuminance = 0x04;
constexpr std::uint8_t kFormatBitmapAlpha = 0x05;
constexpr std::uint8_t kFormatDxt1 = 0x0B;
constexpr std::uint8_t kFormatDxt3 = 0x0C;
constexpr std::uint8_t kFormatDxt5 = 0x0D;
constexpr std::uint8_t kFormatDxn = 0x0E;

constexpr std::uint32_t kDdsPixelFormatFourCc = 0x00000004;

std::uint16_t ReadU16(const std::uint8_t* bytes) {
    const std::uint16_t value = static_cast<std::uint16_t>(bytes[0]) |
        static_cast<std::uint16_t>(static_cast<std::uint16_t>(bytes[1]) << 8);
    return value;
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

enum class PixelEncoding {
    Bgra8,
    Rgba8,
    Bgr8,
    Alpha8,
    Luminance8,
    LuminanceAlpha8,
    BC1,
    BC2,
    BC3,
    BC5
};

struct IwiInfo {
    std::uint8_t version = 0;
    std::uint8_t format = 0;
    std::uint32_t flags = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t depth = 1;
    std::size_t dataOffset = 0;
    std::size_t picmipOffset = 0;
    std::size_t picmipCount = 0;
    bool hasMipmaps = false;
    bool cube = false;
    bool volume = false;
    PixelEncoding encoding = PixelEncoding::BC3;
};

bool ResolveEncoding(std::uint8_t version, std::uint8_t format,
                     PixelEncoding& encoding, std::string& error) {
    switch (format) {
        case kFormatBitmapRgba:
            encoding = version == 27 ? PixelEncoding::Rgba8 : PixelEncoding::Bgra8;
            return true;
        case kFormatBitmapRgb:
            encoding = PixelEncoding::Bgr8;
            return true;
        case kFormatBitmapLuminanceAlpha:
            encoding = PixelEncoding::LuminanceAlpha8;
            return true;
        case kFormatBitmapLuminance:
            encoding = PixelEncoding::Luminance8;
            return true;
        case kFormatBitmapAlpha:
            encoding = PixelEncoding::Alpha8;
            return true;
        case kFormatDxt1:
            encoding = PixelEncoding::BC1;
            return true;
        case kFormatDxt3:
            encoding = PixelEncoding::BC2;
            return true;
        case kFormatDxt5:
            encoding = PixelEncoding::BC3;
            return true;
        case kFormatDxn:
            encoding = PixelEncoding::BC5;
            return true;
        default:
            error = "unsupported IWI image format " + std::to_string(format);
            return false;
    }
}

bool ParseIwi(std::span<const std::uint8_t> data, IwiInfo& info, std::string& error) {
    if (data.size() < 4) {
        error = "IWI version header is truncated";
        return false;
    }
    if (data[0] != 'I' || data[1] != 'W' || data[2] != 'i') {
        error = "invalid IWI magic";
        return false;
    }

    info = {};
    info.version = data[3];

    switch (info.version) {
        case 6:
            info.dataOffset = 28;
            info.picmipOffset = 12;
            info.picmipCount = 4;
            if (data.size() < info.dataOffset) {
                error = "IWI 6 header is truncated";
                return false;
            }
            info.format = data[4];
            info.flags = data[5];
            info.width = ReadU16(data.data() + 6);
            info.height = ReadU16(data.data() + 8);
            info.depth = ReadU16(data.data() + 10);
            info.hasMipmaps = (info.flags & (1u << 1)) == 0;
            info.cube = (info.flags & (1u << 2)) != 0;
            info.volume = (info.flags & (1u << 3)) != 0;
            break;

        case 8: {
            info.dataOffset = 32;
            info.picmipOffset = 16;
            info.picmipCount = 4;
            if (data.size() < info.dataOffset) {
                error = "IWI 8 header is truncated";
                return false;
            }
            info.flags = ReadU32(data.data() + 4);
            info.format = data[8];
            info.width = ReadU16(data.data() + 10);
            info.height = ReadU16(data.data() + 12);
            info.depth = ReadU16(data.data() + 14);
            info.hasMipmaps = (info.flags & (1u << 1)) == 0;
            const std::uint32_t mapType = info.flags & ((1u << 16) | (1u << 17));
            info.cube = mapType == (1u << 16);
            info.volume = mapType == (1u << 17);
            if (mapType == ((1u << 16) | (1u << 17))) {
                error = "IWI 1D textures are not supported";
                return false;
            }
            break;
        }

        case 13:
            info.dataOffset = 48;
            info.picmipOffset = 16;
            info.picmipCount = 8;
            if (data.size() < info.dataOffset) {
                error = "IWI 13 header is truncated";
                return false;
            }
            info.format = data[4];
            info.flags = data[5];
            info.width = ReadU16(data.data() + 6);
            info.height = ReadU16(data.data() + 8);
            info.depth = ReadU16(data.data() + 10);
            info.hasMipmaps = (info.flags & (1u << 1)) == 0;
            info.cube = (info.flags & (1u << 2)) != 0;
            info.volume = (info.flags & (1u << 3)) != 0;
            break;

        case 27:
            info.dataOffset = 64;
            info.picmipOffset = 32;
            info.picmipCount = 8;
            if (data.size() < info.dataOffset) {
                error = "IWI 27 header is truncated";
                return false;
            }
            info.format = data[4];
            info.flags = data[5];
            info.width = ReadU16(data.data() + 6);
            info.height = ReadU16(data.data() + 8);
            info.depth = ReadU16(data.data() + 10);
            info.hasMipmaps = (info.flags & (1u << 1)) == 0;
            info.cube = (info.flags & (1u << 2)) != 0;
            info.volume = (info.flags & (1u << 3)) != 0;
            break;

        default:
            error = "unsupported IWI version " + std::to_string(info.version);
            return false;
    }

    if (info.width == 0 || info.height == 0) {
        error = "IWI has invalid dimensions";
        return false;
    }
    if (info.depth == 0) info.depth = 1;
    if (!ResolveEncoding(info.version, info.format, info.encoding, error)) return false;
    return true;
}

std::size_t SurfaceSize(PixelEncoding encoding, std::uint32_t width,
                        std::uint32_t height) {
    switch (encoding) {
        case PixelEncoding::BC1:
            return static_cast<std::size_t>((width + 3) / 4) * ((height + 3) / 4) * 8;
        case PixelEncoding::BC2:
        case PixelEncoding::BC3:
        case PixelEncoding::BC5:
            return static_cast<std::size_t>((width + 3) / 4) * ((height + 3) / 4) * 16;
        case PixelEncoding::Bgra8:
        case PixelEncoding::Rgba8:
            return static_cast<std::size_t>(width) * height * 4;
        case PixelEncoding::Bgr8:
            return static_cast<std::size_t>(width) * height * 3;
        case PixelEncoding::LuminanceAlpha8:
            return static_cast<std::size_t>(width) * height * 2;
        case PixelEncoding::Alpha8:
        case PixelEncoding::Luminance8:
            return static_cast<std::size_t>(width) * height;
    }
    return 0;
}

struct MipLayout {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t depth = 1;
    std::size_t surfaceSize = 0;
    std::size_t totalSize = 0;
};

std::vector<MipLayout> BuildLayout(const IwiInfo& info) {
    std::vector<MipLayout> levels;
    std::uint32_t width = info.width;
    std::uint32_t height = info.height;
    std::uint32_t depth = info.volume ? info.depth : 1;

    while (true) {
        const std::size_t surfaceSize = SurfaceSize(info.encoding, width, height);
        const std::uint32_t surfaces = info.cube ? 6u : (info.volume ? depth : 1u);
        levels.push_back(MipLayout{
            width,
            height,
            depth,
            surfaceSize,
            surfaceSize * surfaces
        });

        if (!info.hasMipmaps || (width == 1 && height == 1 && depth == 1)) break;
        width = std::max(1u, width / 2);
        height = std::max(1u, height / 2);
        depth = std::max(1u, depth / 2);
    }
    return levels;
}

bool LocateTopSurface(std::span<const std::uint8_t> data, const IwiInfo& info,
                      const std::vector<MipLayout>& levels,
                      std::span<const std::uint8_t>& topSurface, std::string& error) {
    std::size_t currentSize = info.dataOffset;
    std::size_t topOffset = info.dataOffset;

    for (std::size_t reverseIndex = levels.size(); reverseIndex > 0; --reverseIndex) {
        const std::size_t levelIndex = reverseIndex - 1;
        if (currentSize > std::numeric_limits<std::size_t>::max() - levels[levelIndex].totalSize) {
            error = "IWI size overflow";
            return false;
        }
        if (levelIndex == 0) topOffset = currentSize;
        currentSize += levels[levelIndex].totalSize;

        if (levelIndex < info.picmipCount) {
            const std::uint32_t declared = ReadU32(data.data() + info.picmipOffset + levelIndex * 4);
            if (declared != currentSize) {
                error = "IWI has an invalid picmip file size";
                return false;
            }
        }
    }

    if (currentSize > data.size()) {
        error = "IWI pixel data is truncated";
        return false;
    }
    if (topOffset + levels[0].surfaceSize > data.size()) {
        error = "IWI top mip is truncated";
        return false;
    }

    topSurface = data.subspan(topOffset, levels[0].surfaceSize);
    return true;
}

std::array<char, 4> FourCc(PixelEncoding encoding) {
    switch (encoding) {
        case PixelEncoding::BC1: return {'D', 'X', 'T', '1'};
        case PixelEncoding::BC2: return {'D', 'X', 'T', '3'};
        case PixelEncoding::BC3: return {'D', 'X', 'T', '5'};
        case PixelEncoding::BC5: return {'A', 'T', 'I', '2'};
        default: return {'\0', '\0', '\0', '\0'};
    }
}

bool DecodeCompressed(std::span<const std::uint8_t> payload, const IwiInfo& info,
                      ImageRGBA& output, std::string& error) {
    std::vector<std::uint8_t> dds(kDdsHeaderSize + payload.size(), 0);
    std::memcpy(dds.data(), "DDS ", 4);
    WriteU32(dds.data() + 4, 124);
    WriteU32(dds.data() + 8, 0x00081007);
    WriteU32(dds.data() + 12, info.height);
    WriteU32(dds.data() + 16, info.width);
    WriteU32(dds.data() + 20, static_cast<std::uint32_t>(payload.size()));
    WriteU32(dds.data() + 28, 1);
    WriteU32(dds.data() + 76, 32);
    WriteU32(dds.data() + 80, kDdsPixelFormatFourCc);
    const auto fourCc = FourCc(info.encoding);
    std::memcpy(dds.data() + 84, fourCc.data(), fourCc.size());
    WriteU32(dds.data() + 108, 0x00001000);
    std::memcpy(dds.data() + kDdsHeaderSize, payload.data(), payload.size());
    return DecodeDDS(dds, output, error);
}

bool DecodeUncompressed(std::span<const std::uint8_t> payload, const IwiInfo& info,
                        ImageRGBA& output, std::string& error) {
    const std::size_t pixelCount = static_cast<std::size_t>(info.width) * info.height;
    if (pixelCount > std::numeric_limits<std::size_t>::max() / 4) {
        error = "IWI dimensions are too large";
        return false;
    }

    output = {};
    output.width = info.width;
    output.height = info.height;
    output.pixels.resize(pixelCount * 4);

    for (std::size_t index = 0; index < pixelCount; ++index) {
        std::uint8_t r = 0;
        std::uint8_t g = 0;
        std::uint8_t b = 0;
        std::uint8_t a = 255;

        switch (info.encoding) {
            case PixelEncoding::Bgra8:
                b = payload[index * 4 + 0];
                g = payload[index * 4 + 1];
                r = payload[index * 4 + 2];
                a = payload[index * 4 + 3];
                break;
            case PixelEncoding::Rgba8:
                r = payload[index * 4 + 0];
                g = payload[index * 4 + 1];
                b = payload[index * 4 + 2];
                a = payload[index * 4 + 3];
                break;
            case PixelEncoding::Bgr8:
                b = payload[index * 3 + 0];
                g = payload[index * 3 + 1];
                r = payload[index * 3 + 2];
                break;
            case PixelEncoding::Alpha8:
                r = g = b = 255;
                a = payload[index];
                break;
            case PixelEncoding::Luminance8:
                r = g = b = payload[index];
                break;
            case PixelEncoding::LuminanceAlpha8:
                r = g = b = payload[index * 2 + 0];
                a = payload[index * 2 + 1];
                break;
            case PixelEncoding::BC1:
            case PixelEncoding::BC2:
            case PixelEncoding::BC3:
            case PixelEncoding::BC5:
                error = "internal IWI decoding error";
                output = {};
                return false;
        }

        output.pixels[index * 4 + 0] = r;
        output.pixels[index * 4 + 1] = g;
        output.pixels[index * 4 + 2] = b;
        output.pixels[index * 4 + 3] = a;
    }
    return true;
}

std::uint8_t VersionForGame(IwiGame game) {
    switch (game) {
        case IwiGame::IW3: return 6;
        case IwiGame::IW4:
        case IwiGame::IW5: return 8;
        case IwiGame::T5: return 13;
        case IwiGame::T6: return 27;
    }
    return 27;
}

std::size_t HeaderSizeForVersion(std::uint8_t version) {
    switch (version) {
        case 6: return 28;
        case 8: return 32;
        case 13: return 48;
        case 27: return 64;
        default: return 0;
    }
}

std::size_t PicmipOffsetForVersion(std::uint8_t version) {
    switch (version) {
        case 6: return 12;
        case 8: return 16;
        case 13: return 16;
        case 27: return 32;
        default: return 0;
    }
}

std::size_t PicmipCountForVersion(std::uint8_t version) {
    return version == 6 || version == 8 ? 4 : 8;
}

void WriteIwiHeader(std::vector<std::uint8_t>& output, std::uint8_t version,
                    const ImageRGBA& image, std::size_t mipCount,
                    const std::vector<std::size_t>& levelSizes) {
    output[0] = 'I';
    output[1] = 'W';
    output[2] = 'i';
    output[3] = version;

    const std::uint32_t noMipmapsFlag = mipCount <= 1 ? (1u << 1) : 0u;
    if (version == 8) {
        WriteU32(output.data() + 4, noMipmapsFlag);
        output[8] = kFormatDxt5;
        output[9] = 0;
        WriteU16(output.data() + 10, static_cast<std::uint16_t>(image.width));
        WriteU16(output.data() + 12, static_cast<std::uint16_t>(image.height));
        WriteU16(output.data() + 14, 1);
    } else {
        output[4] = kFormatDxt5;
        output[5] = static_cast<std::uint8_t>(noMipmapsFlag);
        WriteU16(output.data() + 6, static_cast<std::uint16_t>(image.width));
        WriteU16(output.data() + 8, static_cast<std::uint16_t>(image.height));
        WriteU16(output.data() + 10, 1);
        // Gamma, maxGlossForMip, and the remaining header bytes are already zeroed.
    }

    std::size_t currentSize = HeaderSizeForVersion(version);
    const std::size_t picmipOffset = PicmipOffsetForVersion(version);
    const std::size_t picmipCount = PicmipCountForVersion(version);
    for (std::size_t reverseIndex = mipCount; reverseIndex > 0; --reverseIndex) {
        const std::size_t levelIndex = reverseIndex - 1;
        currentSize += levelSizes[levelIndex];
        if (levelIndex < picmipCount) {
            WriteU32(output.data() + picmipOffset + levelIndex * 4,
                     static_cast<std::uint32_t>(currentSize));
        }
    }
}

} // namespace

bool DecodeIWI(std::span<const std::uint8_t> data, ImageRGBA& output, std::string& error) {
    output = {};
    error.clear();

    IwiInfo info;
    if (!ParseIwi(data, info, error)) return false;
    const std::vector<MipLayout> levels = BuildLayout(info);
    if (levels.empty() || levels[0].surfaceSize == 0) {
        error = "IWI has an invalid image layout";
        return false;
    }

    std::span<const std::uint8_t> topSurface;
    if (!LocateTopSurface(data, info, levels, topSurface, error)) return false;

    switch (info.encoding) {
        case PixelEncoding::BC1:
        case PixelEncoding::BC2:
        case PixelEncoding::BC3:
        case PixelEncoding::BC5:
            return DecodeCompressed(topSurface, info, output, error);
        case PixelEncoding::Bgra8:
        case PixelEncoding::Rgba8:
        case PixelEncoding::Bgr8:
        case PixelEncoding::Alpha8:
        case PixelEncoding::Luminance8:
        case PixelEncoding::LuminanceAlpha8:
            return DecodeUncompressed(topSurface, info, output, error);
    }

    error = "unsupported IWI encoding";
    return false;
}

bool EncodeIWIBC3(const ImageRGBA& image, IwiGame game,
                  std::vector<std::uint8_t>& output, std::string& error) {
    output.clear();
    error.clear();
    if (!image.valid()) {
        error = "invalid RGBA image";
        return false;
    }
    if (image.width > 65535 || image.height > 65535) {
        error = "IWI dimensions cannot exceed 65535 pixels";
        return false;
    }

    std::vector<std::uint8_t> dds;
    if (!EncodeDDSBC3(image, dds, error)) return false;
    if (dds.size() < kDdsHeaderSize) {
        error = "internal DDS encoder returned a truncated file";
        return false;
    }

    const std::size_t mipCount = std::max<std::size_t>(1, ReadU32(dds.data() + 28));
    std::vector<std::size_t> levelOffsets;
    std::vector<std::size_t> levelSizes;
    levelOffsets.reserve(mipCount);
    levelSizes.reserve(mipCount);

    std::uint32_t width = image.width;
    std::uint32_t height = image.height;
    std::size_t offset = kDdsHeaderSize;
    for (std::size_t level = 0; level < mipCount; ++level) {
        const std::size_t size = SurfaceSize(PixelEncoding::BC3, width, height);
        if (offset > dds.size() || size > dds.size() - offset) {
            error = "internal DDS mip chain is truncated";
            return false;
        }
        levelOffsets.push_back(offset);
        levelSizes.push_back(size);
        offset += size;
        width = std::max(1u, width / 2);
        height = std::max(1u, height / 2);
    }
    if (offset != dds.size()) {
        error = "internal DDS mip chain has an unexpected size";
        return false;
    }

    const std::uint8_t version = VersionForGame(game);
    const std::size_t headerSize = HeaderSizeForVersion(version);
    std::size_t totalSize = headerSize;
    for (const std::size_t size : levelSizes) totalSize += size;
    output.assign(totalSize, 0);

    WriteIwiHeader(output, version, image, mipCount, levelSizes);

    std::size_t outputOffset = headerSize;
    for (std::size_t reverseIndex = mipCount; reverseIndex > 0; --reverseIndex) {
        const std::size_t levelIndex = reverseIndex - 1;
        std::memcpy(output.data() + outputOffset,
                    dds.data() + levelOffsets[levelIndex],
                    levelSizes[levelIndex]);
        outputOffset += levelSizes[levelIndex];
    }
    return true;
}
