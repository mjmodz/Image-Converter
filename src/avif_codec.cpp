#include "avif_codec.h"

#include "image_io.h"
#include "resource.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <system_error>
#include <vector>

namespace {

struct ScopedFile {
    std::filesystem::path path;

    ~ScopedFile() {
        if (!path.empty()) {
            std::error_code ignored;
            std::filesystem::remove(path, ignored);
        }
    }
};

std::wstring WindowsError(DWORD code) {
    wchar_t* buffer = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
            FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        code,
        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<wchar_t*>(&buffer),
        0,
        nullptr);

    if (length == 0 || buffer == nullptr) {
        return L"Windows error " + std::to_wstring(code);
    }

    std::wstring message(buffer, length);
    LocalFree(buffer);
    while (!message.empty() &&
           (message.back() == L'\r' || message.back() == L'\n' ||
            message.back() == L' ' || message.back() == L'.')) {
        message.pop_back();
    }
    return message;
}

std::wstring QuoteArgument(const std::wstring& argument) {
    if (argument.empty()) return L"\"\"";

    const bool needsQuotes = argument.find_first_of(L" \t\n\v\"") != std::wstring::npos;
    if (!needsQuotes) return argument;

    std::wstring quoted;
    quoted.push_back(L'\"');
    std::size_t backslashes = 0;

    for (const wchar_t ch : argument) {
        if (ch == L'\\') {
            ++backslashes;
            continue;
        }

        if (ch == L'\"') {
            quoted.append(backslashes * 2 + 1, L'\\');
            quoted.push_back(L'\"');
            backslashes = 0;
            continue;
        }

        quoted.append(backslashes, L'\\');
        backslashes = 0;
        quoted.push_back(ch);
    }

    quoted.append(backslashes * 2, L'\\');
    quoted.push_back(L'\"');
    return quoted;
}

bool WriteResourceToFile(int resourceId, const std::filesystem::path& path,
                         std::wstring& error) {
    HMODULE module = GetModuleHandleW(nullptr);
    if (module == nullptr) {
        error = L"Could not access the ImageConverter module: " +
                WindowsError(GetLastError());
        return false;
    }

    HRSRC resource = FindResourceW(
        module, MAKEINTRESOURCEW(resourceId), RT_RCDATA);
    if (resource == nullptr) {
        error = L"The embedded AVIF tool resource is missing";
        return false;
    }

    HGLOBAL loaded = LoadResource(module, resource);
    if (loaded == nullptr) {
        error = L"Could not load the embedded AVIF tool resource: " +
                WindowsError(GetLastError());
        return false;
    }

    const DWORD size = SizeofResource(module, resource);
    const void* bytes = LockResource(loaded);
    if (size == 0 || bytes == nullptr) {
        error = L"The embedded AVIF tool resource is empty";
        return false;
    }

    std::error_code filesystemError;
    std::filesystem::create_directories(path.parent_path(), filesystemError);
    if (filesystemError) {
        error = L"Could not create the AVIF tool cache folder";
        return false;
    }

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        error = L"Could not extract the embedded AVIF tool";
        return false;
    }

    output.write(static_cast<const char*>(bytes), static_cast<std::streamsize>(size));
    if (!output) {
        error = L"Could not write the embedded AVIF tool";
        output.close();
        std::filesystem::remove(path, filesystemError);
        return false;
    }
    return true;
}

bool GetTemporaryRoot(std::filesystem::path& root, std::wstring& error) {
    wchar_t buffer[MAX_PATH + 1]{};
    const DWORD length = GetTempPathW(MAX_PATH, buffer);
    if (length == 0 || length > MAX_PATH) {
        error = L"Could not locate the Windows temporary folder: " +
                WindowsError(GetLastError());
        return false;
    }

    root = std::filesystem::path(buffer) / L"ImageConverter";
    std::error_code filesystemError;
    std::filesystem::create_directories(root, filesystemError);
    if (filesystemError) {
        error = L"Could not create the ImageConverter temporary folder";
        return false;
    }
    return true;
}

bool EnsureAVIFTools(std::filesystem::path& encoder,
                     std::filesystem::path& decoder,
                     std::wstring& error) {
    static std::mutex mutex;
    static bool ready = false;
    static std::filesystem::path cachedEncoder;
    static std::filesystem::path cachedDecoder;

    std::lock_guard<std::mutex> lock(mutex);
    if (ready) {
        encoder = cachedEncoder;
        decoder = cachedDecoder;
        return true;
    }

    std::filesystem::path temporaryRoot;
    if (!GetTemporaryRoot(temporaryRoot, error)) return false;

    const std::filesystem::path toolRoot = temporaryRoot / L"avif-tools-1.4.2";
    cachedEncoder = toolRoot / L"avifenc.exe";
    cachedDecoder = toolRoot / L"avifdec.exe";

    if (!WriteResourceToFile(IDR_AVIFENC, cachedEncoder, error) ||
        !WriteResourceToFile(IDR_AVIFDEC, cachedDecoder, error)) {
        cachedEncoder.clear();
        cachedDecoder.clear();
        return false;
    }

    ready = true;
    encoder = cachedEncoder;
    decoder = cachedDecoder;
    return true;
}

bool RunTool(const std::filesystem::path& executable,
             const std::vector<std::wstring>& arguments,
             std::wstring& error) {
    std::wstring commandLine = QuoteArgument(executable.wstring());
    for (const std::wstring& argument : arguments) {
        commandLine.push_back(L' ');
        commandLine += QuoteArgument(argument);
    }

    std::vector<wchar_t> mutableCommand(commandLine.begin(), commandLine.end());
    mutableCommand.push_back(L'\0');

    HANDLE nullHandle = CreateFileW(
        L"NUL", GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL, nullptr);

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    BOOL inheritHandles = FALSE;
    if (nullHandle != INVALID_HANDLE_VALUE) {
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = nullHandle;
        startup.hStdOutput = nullHandle;
        startup.hStdError = nullHandle;
        inheritHandles = TRUE;
    }

    PROCESS_INFORMATION process{};
    const BOOL started = CreateProcessW(
        executable.c_str(), mutableCommand.data(), nullptr, nullptr,
        inheritHandles, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);

    if (nullHandle != INVALID_HANDLE_VALUE) CloseHandle(nullHandle);

    if (!started) {
        error = L"Could not start the embedded AVIF tool: " +
                WindowsError(GetLastError());
        return false;
    }

    const DWORD waitResult = WaitForSingleObject(process.hProcess, INFINITE);
    const DWORD waitError = (waitResult == WAIT_FAILED) ? GetLastError() : ERROR_SUCCESS;
    DWORD exitCode = 1;
    const BOOL readExitCode = GetExitCodeProcess(process.hProcess, &exitCode);
    const DWORD exitCodeError = readExitCode ? ERROR_SUCCESS : GetLastError();
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);

    if (waitResult != WAIT_OBJECT_0) {
        error = L"The embedded AVIF tool did not finish correctly";
        if (waitResult == WAIT_FAILED) {
            error += L": " + WindowsError(waitError);
        }
        return false;
    }
    if (!readExitCode) {
        error = L"Could not read the embedded AVIF tool result: " +
                WindowsError(exitCodeError);
        return false;
    }
    if (exitCode != 0) {
        error = L"The embedded AVIF tool failed with exit code " +
                std::to_wstring(exitCode);
        return false;
    }
    return true;
}

std::filesystem::path UniqueTemporaryFile(const std::filesystem::path& root,
                                          const wchar_t* extension) {
    static std::atomic<std::uint64_t> counter{0};
    const std::uint64_t value = ++counter;
    const std::wstring filename =
        L"image-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
        std::to_wstring(GetCurrentThreadId()) + L"-" +
        std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(value) +
        extension;
    return root / filename;
}

} // namespace

bool LoadAVIF(const std::filesystem::path& path, ImageRGBA& image,
              std::wstring& error) {
    image = {};
    error.clear();

    std::filesystem::path encoder;
    std::filesystem::path decoder;
    if (!EnsureAVIFTools(encoder, decoder, error)) return false;

    std::filesystem::path temporaryRoot;
    if (!GetTemporaryRoot(temporaryRoot, error)) return false;

    ScopedFile decodedPng{UniqueTemporaryFile(temporaryRoot, L".png")};
    if (!RunTool(decoder, {path.wstring(), decodedPng.path.wstring()}, error)) {
        error = L"Could not decode AVIF: " + error;
        return false;
    }

    if (!LoadStandardImage(decodedPng.path, image, error)) {
        error = L"Could not load the decoded AVIF pixels: " + error;
        return false;
    }
    return true;
}

bool SaveAVIF(const std::filesystem::path& path, const ImageRGBA& image,
              std::wstring& error) {
    error.clear();
    if (!image.valid()) {
        error = L"Invalid RGBA image";
        return false;
    }

    std::filesystem::path encoder;
    std::filesystem::path decoder;
    if (!EnsureAVIFTools(encoder, decoder, error)) return false;

    std::filesystem::path temporaryRoot;
    if (!GetTemporaryRoot(temporaryRoot, error)) return false;

    ScopedFile sourcePng{UniqueTemporaryFile(temporaryRoot, L".png")};
    if (!SaveStandardImage(sourcePng.path, image, StandardImageFormat::Png, error)) {
        error = L"Could not prepare AVIF input pixels: " + error;
        return false;
    }

    if (!RunTool(encoder,
                 {L"--lossless", L"--speed", L"6", sourcePng.path.wstring(),
                  path.wstring()},
                 error)) {
        error = L"Could not encode AVIF: " + error;
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
        return false;
    }
    return true;
}
