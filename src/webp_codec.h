#pragma once

#include "dds_codec.h"

#include <filesystem>
#include <string>

bool LoadWebP(const std::filesystem::path& path, ImageRGBA& image, std::wstring& error);
bool SaveWebP(const std::filesystem::path& path, const ImageRGBA& image, std::wstring& error);
