#pragma once

#include "dds_codec.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

enum class IwiGame {
    IW3,
    IW4,
    IW5,
    T5,
    T6
};

bool DecodeIWI(std::span<const std::uint8_t> data, ImageRGBA& output, std::string& error);
bool EncodeIWIBC3(const ImageRGBA& image, IwiGame game,
                  std::vector<std::uint8_t>& output, std::string& error);
