#pragma once

#include "dds_codec.h"

#include <filesystem>
#include <string>

bool LoadTGA(const std::filesystem::path& path, ImageRGBA& image, std::wstring& error);
bool SaveTGA(const std::filesystem::path& path, const ImageRGBA& image, std::wstring& error);
