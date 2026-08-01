#pragma once

#include "dds_codec.h"

#include <filesystem>
#include <string>

enum class StandardImageFormat {
    Png,
    Jpeg,
    Bmp,
    Tiff
};

bool LoadStandardImage(const std::filesystem::path& path, ImageRGBA& image, std::wstring& error);
bool SaveStandardImage(const std::filesystem::path& path, const ImageRGBA& image,
                       StandardImageFormat format, std::wstring& error);
