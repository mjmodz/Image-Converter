#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

struct ImageRGBA {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> pixels;

    [[nodiscard]] bool valid() const noexcept {
        return width > 0 && height > 0 &&
               pixels.size() == static_cast<std::size_t>(width) * height * 4;
    }
};

bool DecodeDDS(std::span<const std::uint8_t> data, ImageRGBA& output, std::string& error);
bool EncodeDDSBC3(const ImageRGBA& image, std::vector<std::uint8_t>& output, std::string& error);
