#include <windows.h>
#include <objbase.h>
#include <conio.h>

#include "avif_codec.h"
#include "dds_codec.h"
#include "image_io.h"
#include "iwi_codec.h"
#include "tga_codec.h"
#include "webp_codec.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

namespace {

enum class ConsoleColor : WORD {
    Default = 7,
    Purple = 13,
    Green = 10,
    Red = 12,
    Yellow = 14,
    Cyan = 11
};

enum class ImageFormat {
    Png,
    Dds,
    Tga,
    Jpeg,
    Bmp,
    Tiff,
    WebP,
    Avif,
    Iwi
};

struct FormatInfo {
    ImageFormat format;
    const wchar_t* menuName;
    const wchar_t* statusName;
    const wchar_t* extension;
    const wchar_t* folder;
};

constexpr std::array<FormatInfo, 9> kFormats{{
    {ImageFormat::Png,  L"PNG",          L"PNG",  L".png",  L"png"},
    {ImageFormat::Dds,  L"DDS",          L"DDS",  L".dds",  L"dds"},
    {ImageFormat::Tga,  L"TGA",          L"TGA",  L".tga",  L"tga"},
    {ImageFormat::Jpeg, L"JPEG",         L"JPEG", L".jpg",  L"jpeg"},
    {ImageFormat::Bmp,  L"BMP",          L"BMP",  L".bmp",  L"bmp"},
    {ImageFormat::Tiff, L"TIFF",         L"TIFF", L".tif",  L"tiff"},
    {ImageFormat::WebP, L"WebP",         L"WebP", L".webp", L"webp"},
    {ImageFormat::Avif, L"AVIF",         L"AVIF", L".avif", L"avif"},
    {ImageFormat::Iwi,  L"IWI",          L"IWI",  L".iwi",  L"iwi"}
}};

struct InputFile {
    fs::path path;
    ImageFormat format;
};

HANDLE ConsoleHandle() {
    static HANDLE handle = GetStdHandle(STD_OUTPUT_HANDLE);
    return handle;
}

void SetColor(ConsoleColor color) {
    const HANDLE handle = ConsoleHandle();
    if (handle != INVALID_HANDLE_VALUE && handle != nullptr) {
        SetConsoleTextAttribute(handle, static_cast<WORD>(color));
    }
}

void PrintBanner() {
    SetColor(ConsoleColor::Cyan);
    std::wcout << L"+======================================================================+\n";
    std::wcout << L"|";
    SetColor(ConsoleColor::Purple);
    std::wcout << L"                  ImageConverter  //  Created by MJ                   ";
    SetColor(ConsoleColor::Cyan);
    std::wcout << L"|\n";
    std::wcout << L"+======================================================================+\n\n";
    SetColor(ConsoleColor::Default);
}

void PrintStatus(const std::wstring& label, ConsoleColor color, const std::wstring& message) {
    std::wcout << L"  [";
    SetColor(color);
    std::wcout.width(6);
    std::wcout.setf(std::ios::left, std::ios::adjustfield);
    std::wcout << label;
    SetColor(ConsoleColor::Default);
    std::wcout << L"] " << message << L'\n';
}

void Finish() {
    std::wcout << L"  Press Any Key to Close...";
    _getch();
    std::wcout << L'\n';
}

std::wstring Lowercase(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(), [](wchar_t character) {
        return static_cast<wchar_t>(towlower(character));
    });
    return value;
}

std::wstring NarrowError(const std::string& value) {
    return std::wstring(value.begin(), value.end());
}

const FormatInfo& GetFormatInfo(ImageFormat format) {
    for (const FormatInfo& info : kFormats) {
        if (info.format == format) return info;
    }
    return kFormats[0];
}

void PrintQueueSummary(const std::vector<InputFile>& inputs) {
    for (const FormatInfo& info : kFormats) {
        std::size_t count = 0;
        for (const InputFile& input : inputs) {
            if (input.format == info.format) {
                ++count;
            }
        }
        if (count == 0) {
            continue;
        }

        std::wstring message = std::to_wstring(count) + L" " + info.statusName +
            (count == 1 ? L" detected" : L" files detected");
        PrintStatus(L"QUEUE", ConsoleColor::Cyan, message);
    }
}

std::optional<ImageFormat> DetectFormat(const fs::path& path) {
    const std::wstring extension = Lowercase(path.extension().wstring());
    if (extension == L".png") return ImageFormat::Png;
    if (extension == L".dds") return ImageFormat::Dds;
    if (extension == L".tga") return ImageFormat::Tga;
    if (extension == L".jpg" || extension == L".jpeg" || extension == L".jpe" ||
        extension == L".jfif") {
        return ImageFormat::Jpeg;
    }
    if (extension == L".bmp" || extension == L".dib") return ImageFormat::Bmp;
    if (extension == L".tif" || extension == L".tiff") return ImageFormat::Tiff;
    if (extension == L".webp") return ImageFormat::WebP;
    if (extension == L".avif") return ImageFormat::Avif;
    if (extension == L".iwi") return ImageFormat::Iwi;
    return std::nullopt;
}

fs::path ApplicationDirectory(std::wstring& error) {
    std::vector<wchar_t> buffer(512);
    while (true) {
        const DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
                                                static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            error = L"GetModuleFileNameW failed";
            return {};
        }
        if (static_cast<std::size_t>(length) < buffer.size() - 1) {
            return fs::path(std::wstring(buffer.data(), length)).parent_path();
        }
        if (buffer.size() >= 32768) {
            error = L"Executable path is too long";
            return {};
        }
        buffer.resize(buffer.size() * 2);
    }
}

bool AddInputFile(const fs::path& source, std::set<std::wstring>& seen,
                  std::vector<InputFile>& files) {
    std::error_code ec;
    fs::path absolute = fs::absolute(source, ec);
    if (ec) absolute = source;
    absolute = absolute.lexically_normal();

    const std::optional<ImageFormat> format = DetectFormat(absolute);
    if (!format) return false;

    const std::wstring key = Lowercase(absolute.wstring());
    if (!seen.insert(key).second) return false;
    files.push_back(InputFile{absolute, *format});
    return true;
}

bool CollectInputs(int argc, wchar_t* argv[], std::vector<InputFile>& files,
                   std::wstring& error) {
    std::set<std::wstring> seen;
    for (int argumentIndex = 1; argumentIndex < argc; ++argumentIndex) {
        fs::path path = argv[argumentIndex];
        std::error_code ec;
        const fs::file_status status = fs::status(path, ec);
        if (ec || !fs::exists(status)) {
            error = L"Cannot open \"" + path.wstring() + L"\"";
            return false;
        }

        if (fs::is_directory(status)) {
            fs::recursive_directory_iterator iterator(
                path,
                fs::directory_options::skip_permission_denied,
                ec);
            const fs::recursive_directory_iterator end;
            if (ec) {
                error = L"Cannot scan folder \"" + path.wstring() + L"\"";
                return false;
            }
            while (iterator != end) {
                const fs::directory_entry entry = *iterator;
                if (entry.is_regular_file(ec) && !ec) {
                    AddInputFile(entry.path(), seen, files);
                }
                ec.clear();
                iterator.increment(ec);
                if (ec) {
                    error = L"Could not finish scanning \"" + path.wstring() + L"\"";
                    return false;
                }
            }
            continue;
        }

        if (!AddInputFile(path, seen, files)) {
            PrintStatus(L"SKIP", ConsoleColor::Yellow,
                        path.filename().wstring() + L" is not a supported image file");
        }
    }

    std::sort(files.begin(), files.end(), [](const InputFile& first, const InputFile& second) {
        return Lowercase(first.path.wstring()) < Lowercase(second.path.wstring());
    });
    return true;
}

ImageFormat SelectOutputFormat() {
    std::wcout << L"Select output format:\n\n";
    for (std::size_t index = 0; index < kFormats.size(); ++index) {
        std::wcout << L"[" << index + 1 << L"] " << kFormats[index].menuName << L'\n';
    }
    std::wcout << L"\nChoice: ";

    while (true) {
        const int key = _getch();
        if (key >= '1' && key <= '9') {
            std::wcout << static_cast<wchar_t>(key) << L"\n\n";
            return kFormats[static_cast<std::size_t>(key - '1')].format;
        }
    }
}

IwiGame SelectIwiGame() {
    std::wcout << L"Select the game to convert to:\n\n";
    std::wcout << L"[1] Call of Duty 4: Modern Warfare (IW3)\n";
    std::wcout << L"[2] Call of Duty: Modern Warfare 2 (IW4)\n";
    std::wcout << L"[3] Call of Duty: Modern Warfare 3 (IW5)\n";
    std::wcout << L"[4] Call of Duty: Black Ops (T5)\n";
    std::wcout << L"[5] Call of Duty: Black Ops II (T6)\n";
    std::wcout << L"\nChoice: ";

    while (true) {
        const int key = _getch();
        if (key >= '1' && key <= '5') {
            std::wcout << static_cast<wchar_t>(key) << L"\n\n";
            switch (key) {
                case '1': return IwiGame::IW3;
                case '2': return IwiGame::IW4;
                case '3': return IwiGame::IW5;
                case '4': return IwiGame::T5;
                case '5': return IwiGame::T6;
                default: break;
            }
        }
    }
}

bool ReadFile(const fs::path& path, std::vector<std::uint8_t>& data, std::wstring& error) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) {
        error = L"Could not open the input file";
        return false;
    }
    const std::streamoff size = input.tellg();
    if (size <= 0) {
        error = L"The input file is empty";
        return false;
    }
    if (static_cast<std::uint64_t>(size) > 2ull * 1024 * 1024 * 1024) {
        error = L"The input file is too large";
        return false;
    }
    data.resize(static_cast<std::size_t>(size));
    input.seekg(0, std::ios::beg);
    if (!input.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(size))) {
        error = L"Could not read the input file";
        data.clear();
        return false;
    }
    return true;
}

bool WriteFile(const fs::path& path, const std::vector<std::uint8_t>& data,
               std::wstring& error) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        error = L"Could not create the output file";
        return false;
    }
    output.write(reinterpret_cast<const char*>(data.data()),
                 static_cast<std::streamsize>(data.size()));
    if (!output) {
        error = L"Could not write the output file";
        output.close();
        std::error_code ignored;
        fs::remove(path, ignored);
        return false;
    }
    return true;
}

fs::path OutputName(const fs::path& input, const wchar_t* extension) {
    fs::path name = input.filename();
    name.replace_extension(extension);
    return name;
}

bool LoadInputImage(const InputFile& input, ImageRGBA& image, std::wstring& error) {
    if (input.format == ImageFormat::Dds) {
        std::vector<std::uint8_t> data;
        if (!ReadFile(input.path, data, error)) return false;

        std::string codecError;
        if (!DecodeDDS(data, image, codecError)) {
            error = NarrowError(codecError);
            return false;
        }
        return true;
    }

    if (input.format == ImageFormat::Tga) {
        return LoadTGA(input.path, image, error);
    }

    if (input.format == ImageFormat::WebP) {
        return LoadWebP(input.path, image, error);
    }

    if (input.format == ImageFormat::Avif) {
        return LoadAVIF(input.path, image, error);
    }

    if (input.format == ImageFormat::Iwi) {
        std::vector<std::uint8_t> data;
        if (!ReadFile(input.path, data, error)) return false;

        std::string codecError;
        if (!DecodeIWI(data, image, codecError)) {
            error = NarrowError(codecError);
            return false;
        }
        return true;
    }

    return LoadStandardImage(input.path, image, error);
}

bool SaveOutputImage(const fs::path& outputPath, ImageFormat format,
                     const ImageRGBA& image, const std::optional<IwiGame>& iwiGame,
                     std::wstring& error) {
    if (format == ImageFormat::Dds) {
        std::vector<std::uint8_t> data;
        std::string codecError;
        if (!EncodeDDSBC3(image, data, codecError)) {
            error = NarrowError(codecError);
            return false;
        }
        return WriteFile(outputPath, data, error);
    }

    if (format == ImageFormat::Tga) {
        return SaveTGA(outputPath, image, error);
    }

    if (format == ImageFormat::WebP) {
        return SaveWebP(outputPath, image, error);
    }

    if (format == ImageFormat::Avif) {
        return SaveAVIF(outputPath, image, error);
    }

    if (format == ImageFormat::Iwi) {
        if (!iwiGame) {
            error = L"No Call of Duty game was selected";
            return false;
        }
        std::vector<std::uint8_t> data;
        std::string codecError;
        if (!EncodeIWIBC3(image, *iwiGame, data, codecError)) {
            error = NarrowError(codecError);
            return false;
        }
        return WriteFile(outputPath, data, error);
    }

    StandardImageFormat standardFormat = StandardImageFormat::Png;
    switch (format) {
        case ImageFormat::Png: standardFormat = StandardImageFormat::Png; break;
        case ImageFormat::Jpeg: standardFormat = StandardImageFormat::Jpeg; break;
        case ImageFormat::Bmp: standardFormat = StandardImageFormat::Bmp; break;
        case ImageFormat::Tiff: standardFormat = StandardImageFormat::Tiff; break;
        case ImageFormat::Dds:
        case ImageFormat::Tga:
        case ImageFormat::WebP:
        case ImageFormat::Avif:
        case ImageFormat::Iwi:
            break;
    }
    return SaveStandardImage(outputPath, image, standardFormat, error);
}

} // namespace

int wmain(int argc, wchar_t* argv[]) {
    SetConsoleTitleW(L"ImageConverter");
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comInitialized = SUCCEEDED(comResult);

    PrintBanner();

    if (FAILED(comResult) && comResult != RPC_E_CHANGED_MODE) {
        PrintStatus(L"ERROR", ConsoleColor::Red, L"Could not initialize Windows image services");
        Finish();
        return 1;
    }

    std::vector<InputFile> inputs;
    std::wstring error;
    if (!CollectInputs(argc, argv, inputs, error)) {
        PrintStatus(L"ERROR", ConsoleColor::Red, error);
        if (comInitialized) CoUninitialize();
        Finish();
        return 1;
    }
    if (inputs.empty()) {
        PrintStatus(L"READY", ConsoleColor::Yellow,
                    L"Drag supported image files or folders onto ImageConverter.exe");
        PrintStatus(L"FORMATS", ConsoleColor::Cyan,
                    L"PNG, DDS, TGA, JPEG, BMP, TIFF, WebP, AVIF, and IWI");
        std::wcout << L'\n';
        if (comInitialized) CoUninitialize();
        Finish();
        return 0;
    }

    PrintQueueSummary(inputs);
    std::wcout << L'\n';
    const ImageFormat outputFormat = SelectOutputFormat();
    const FormatInfo& outputInfo = GetFormatInfo(outputFormat);
    std::optional<IwiGame> iwiGame;
    if (outputFormat == ImageFormat::Iwi) {
        iwiGame = SelectIwiGame();
    }

    const fs::path baseDirectory = ApplicationDirectory(error);
    if (baseDirectory.empty()) {
        PrintStatus(L"ERROR", ConsoleColor::Red, L"Could not locate the converter folder: " + error);
        if (comInitialized) CoUninitialize();
        Finish();
        return 1;
    }

    const fs::path outputDirectory = baseDirectory;

    std::size_t converted = 0;
    std::size_t failures = 0;

    for (const InputFile& input : inputs) {
        ImageRGBA image;
        std::wstring conversionError;
        if (!LoadInputImage(input, image, conversionError)) {
            ++failures;
            PrintStatus(L"FAILED", ConsoleColor::Red,
                        input.path.filename().wstring() + L" - " + conversionError);
            continue;
        }

        const fs::path outputPath = outputDirectory /
            OutputName(input.path, outputInfo.extension);
        if (!SaveOutputImage(outputPath, outputFormat, image, iwiGame, conversionError)) {
            ++failures;
            std::error_code ignored;
            fs::remove(outputPath, ignored);
            PrintStatus(L"FAILED", ConsoleColor::Red,
                        input.path.filename().wstring() + L" - " + conversionError);
            continue;
        }

        ++converted;
        PrintStatus(L"OK", ConsoleColor::Green,
                    input.path.filename().wstring() + L" -> " + outputPath.filename().wstring());
    }

    std::wcout << L'\n';
    if (failures == 0) {
        PrintStatus(L"DONE", ConsoleColor::Green,
                    L"Converted " + std::to_wstring(converted) + L" image(s) successfully");
    } else {
        PrintStatus(L"DONE", ConsoleColor::Yellow,
                    L"Converted " + std::to_wstring(converted) + L" image(s); " +
                    std::to_wstring(failures) + L" failed");
    }
    PrintStatus(outputInfo.statusName, ConsoleColor::Cyan,
                std::to_wstring(converted) + L" file(s) written to " + outputDirectory.wstring());
    if (outputFormat == ImageFormat::Dds) {
        PrintStatus(L"FORMAT", ConsoleColor::Cyan, L"DXT5 / BC3 with full mipmaps");
    } else if (outputFormat == ImageFormat::Avif) {
        PrintStatus(L"FORMAT", ConsoleColor::Cyan, L"Lossless RGBA AVIF");
    }
    std::wcout << L'\n';

    if (comInitialized) CoUninitialize();
    Finish();
    return failures == 0 ? 0 : 2;
}
