#include "webp_codec.h"

#include <webp/decode.h>
#include <webp/encode.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <vector>

namespace {

bool ReadFile(const std::filesystem::path& path, std::vector<std::uint8_t>& data,
              std::wstring& error) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) {
        error = L"Could not open WebP file";
        return false;
    }

    const std::streamoff size = input.tellg();
    if (size <= 0) {
        error = L"The WebP file is empty";
        return false;
    }
    if (static_cast<std::uint64_t>(size) > 2ull * 1024 * 1024 * 1024) {
        error = L"The WebP file is too large";
        return false;
    }

    data.resize(static_cast<std::size_t>(size));
    input.seekg(0, std::ios::beg);
    if (!input.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(size))) {
        error = L"Could not read WebP file";
        data.clear();
        return false;
    }
    return true;
}

bool WriteFile(const std::filesystem::path& path, const std::uint8_t* data,
               std::size_t size, std::wstring& error) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        error = L"Could not create WebP file";
        return false;
    }

    output.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    if (!output) {
        error = L"Could not write WebP file";
        output.close();
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
        return false;
    }
    return true;
}

} // namespace

bool LoadWebP(const std::filesystem::path& path, ImageRGBA& image, std::wstring& error) {
    image = {};
    error.clear();

    std::vector<std::uint8_t> data;
    if (!ReadFile(path, data, error)) return false;

    int width = 0;
    int height = 0;
    if (!WebPGetInfo(data.data(), data.size(), &width, &height)) {
        error = L"Invalid or unsupported WebP file";
        return false;
    }
    if (width <= 0 || height <= 0 || width > 32768 || height > 32768) {
        error = L"Invalid or unsupported WebP dimensions";
        return false;
    }

    const std::uint64_t size64 = static_cast<std::uint64_t>(width) * height * 4;
    if (size64 > std::numeric_limits<std::size_t>::max()) {
        error = L"WebP image is too large";
        return false;
    }

    std::uint8_t* decoded = WebPDecodeRGBA(data.data(), data.size(), &width, &height);
    if (!decoded) {
        error = L"Could not decode WebP pixels";
        return false;
    }

    image.width = static_cast<std::uint32_t>(width);
    image.height = static_cast<std::uint32_t>(height);
    image.pixels.assign(decoded, decoded + static_cast<std::size_t>(size64));
    WebPFree(decoded);
    return true;
}

bool SaveWebP(const std::filesystem::path& path, const ImageRGBA& image, std::wstring& error) {
    error.clear();
    if (!image.valid()) {
        error = L"Invalid RGBA image";
        return false;
    }
    if (image.width > static_cast<std::uint32_t>(std::numeric_limits<int>::max()) ||
        image.height > static_cast<std::uint32_t>(std::numeric_limits<int>::max()) ||
        image.width > static_cast<std::uint32_t>(std::numeric_limits<int>::max() / 4)) {
        error = L"Image is too large to encode as WebP";
        return false;
    }

    std::uint8_t* encoded = nullptr;
    const std::size_t encodedSize = WebPEncodeLosslessRGBA(
        image.pixels.data(),
        static_cast<int>(image.width),
        static_cast<int>(image.height),
        static_cast<int>(image.width * 4),
        &encoded);
    if (encodedSize == 0 || !encoded) {
        error = L"Could not encode WebP image";
        return false;
    }

    const bool success = WriteFile(path, encoded, encodedSize, error);
    WebPFree(encoded);
    return success;
}
