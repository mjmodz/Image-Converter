#pragma once

#include "dds_codec.h"

#include <filesystem>
#include <string>

bool LoadAVIF(const std::filesystem::path& path, ImageRGBA& image, std::wstring& error);
bool SaveAVIF(const std::filesystem::path& path, const ImageRGBA& image, std::wstring& error);
