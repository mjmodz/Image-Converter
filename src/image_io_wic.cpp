#include <windows.h>
#include <objbase.h>
#include <wincodec.h>

#include "image_io.h"

#include <cstdint>
#include <filesystem>
#include <limits>
#include <string>

namespace {

template <typename T>
class ComObject {
public:
    ComObject() = default;
    ~ComObject() { reset(); }

    ComObject(const ComObject&) = delete;
    ComObject& operator=(const ComObject&) = delete;

    T** put() {
        reset();
        return &value_;
    }

    T* get() const { return value_; }
    T* operator->() const { return value_; }
    explicit operator bool() const { return value_ != nullptr; }

    void reset(T* replacement = nullptr) {
        if (value_) value_->Release();
        value_ = replacement;
    }

private:
    T* value_ = nullptr;
};

std::wstring HResultMessage(HRESULT result) {
    wchar_t* message = nullptr;
    const DWORD count = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        static_cast<DWORD>(result),
        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<wchar_t*>(&message),
        0,
        nullptr);

    std::wstring output;
    if (count > 0 && message) {
        output.assign(message, count);
        while (!output.empty() &&
               (output.back() == L'\r' || output.back() == L'\n' || output.back() == L' ')) {
            output.pop_back();
        }
    } else {
        wchar_t buffer[32]{};
        swprintf_s(buffer, L"HRESULT 0x%08X", static_cast<unsigned int>(result));
        output = buffer;
    }
    if (message) LocalFree(message);
    return output;
}

bool Failed(HRESULT result, const wchar_t* action, std::wstring& error) {
    if (SUCCEEDED(result)) return false;
    error = std::wstring(action) + L": " + HResultMessage(result);
    return true;
}

bool CreateFactory(ComObject<IWICImagingFactory>& factory, std::wstring& error) {
    const HRESULT result = CoCreateInstance(
        CLSID_WICImagingFactory,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_IWICImagingFactory,
        reinterpret_cast<void**>(factory.put()));
    return !Failed(result, L"Could not initialize Windows Imaging Component", error);
}

const GUID& ContainerGuid(StandardImageFormat format) {
    switch (format) {
        case StandardImageFormat::Png: return GUID_ContainerFormatPng;
        case StandardImageFormat::Jpeg: return GUID_ContainerFormatJpeg;
        case StandardImageFormat::Bmp: return GUID_ContainerFormatBmp;
        case StandardImageFormat::Tiff: return GUID_ContainerFormatTiff;
    }
    return GUID_ContainerFormatPng;
}

const wchar_t* FormatName(StandardImageFormat format) {
    switch (format) {
        case StandardImageFormat::Png: return L"PNG";
        case StandardImageFormat::Jpeg: return L"JPEG";
        case StandardImageFormat::Bmp: return L"BMP";
        case StandardImageFormat::Tiff: return L"TIFF";
    }
    return L"image";
}

} // namespace

bool LoadStandardImage(const std::filesystem::path& path, ImageRGBA& image, std::wstring& error) {
    image = {};
    error.clear();

    ComObject<IWICImagingFactory> factory;
    if (!CreateFactory(factory, error)) return false;

    ComObject<IWICBitmapDecoder> decoder;
    HRESULT result = factory->CreateDecoderFromFilename(
        path.c_str(),
        nullptr,
        GENERIC_READ,
        WICDecodeMetadataCacheOnLoad,
        decoder.put());
    if (Failed(result, L"Could not open image", error)) return false;

    ComObject<IWICBitmapFrameDecode> frame;
    result = decoder->GetFrame(0, frame.put());
    if (Failed(result, L"Could not read image frame", error)) return false;

    UINT width = 0;
    UINT height = 0;
    result = frame->GetSize(&width, &height);
    if (Failed(result, L"Could not read image dimensions", error)) return false;
    if (width == 0 || height == 0 || width > 32768 || height > 32768) {
        error = L"Invalid or unsupported image dimensions";
        return false;
    }

    const std::uint64_t stride64 = static_cast<std::uint64_t>(width) * 4;
    const std::uint64_t size64 = stride64 * height;
    if (stride64 > std::numeric_limits<UINT>::max() ||
        size64 > std::numeric_limits<UINT>::max()) {
        error = L"Image is too large";
        return false;
    }

    ComObject<IWICFormatConverter> converter;
    result = factory->CreateFormatConverter(converter.put());
    if (Failed(result, L"Could not create image format converter", error)) return false;

    result = converter->Initialize(
        frame.get(),
        GUID_WICPixelFormat32bppRGBA,
        WICBitmapDitherTypeNone,
        nullptr,
        0.0,
        WICBitmapPaletteTypeCustom);
    if (Failed(result, L"Could not convert image to RGBA", error)) return false;

    image.width = width;
    image.height = height;
    image.pixels.resize(static_cast<std::size_t>(size64));
    result = converter->CopyPixels(
        nullptr,
        static_cast<UINT>(stride64),
        static_cast<UINT>(size64),
        image.pixels.data());
    if (Failed(result, L"Could not read image pixels", error)) {
        image = {};
        return false;
    }
    return true;
}

bool SaveStandardImage(const std::filesystem::path& path, const ImageRGBA& image,
                       StandardImageFormat format, std::wstring& error) {
    error.clear();
    if (!image.valid()) {
        error = L"Invalid RGBA image";
        return false;
    }

    const std::uint64_t stride64 = static_cast<std::uint64_t>(image.width) * 4;
    const std::uint64_t size64 = stride64 * image.height;
    if (stride64 > std::numeric_limits<UINT>::max() ||
        size64 > std::numeric_limits<UINT>::max()) {
        error = L"Image is too large to write";
        return false;
    }

    ComObject<IWICImagingFactory> factory;
    if (!CreateFactory(factory, error)) return false;

    ComObject<IWICStream> stream;
    HRESULT result = factory->CreateStream(stream.put());
    if (Failed(result, L"Could not create output stream", error)) return false;

    result = stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE);
    if (Failed(result, L"Could not create output file", error)) return false;

    ComObject<IWICBitmapEncoder> encoder;
    result = factory->CreateEncoder(ContainerGuid(format), nullptr, encoder.put());
    if (FAILED(result)) {
        const std::wstring action = std::wstring(L"Could not create ") + FormatName(format) + L" encoder";
        Failed(result, action.c_str(), error);
        return false;
    }

    result = encoder->Initialize(stream.get(), WICBitmapEncoderNoCache);
    if (Failed(result, L"Could not initialize image encoder", error)) return false;

    ComObject<IWICBitmapFrameEncode> frame;
    IPropertyBag2* options = nullptr;
    result = encoder->CreateNewFrame(frame.put(), &options);
    if (Failed(result, L"Could not create output frame", error)) {
        if (options) options->Release();
        return false;
    }

    if (format == StandardImageFormat::Jpeg && options != nullptr) {
        PROPBAG2 property{};
        property.pstrName = const_cast<LPOLESTR>(L"ImageQuality");

        VARIANT value{};
        value.vt = VT_R4;
        value.fltVal = 0.95f;
        options->Write(1, &property, &value);
    }

    result = frame->Initialize(options);
    if (options) options->Release();
    if (Failed(result, L"Could not initialize output frame", error)) return false;

    result = frame->SetSize(image.width, image.height);
    if (Failed(result, L"Could not set output dimensions", error)) return false;

    WICPixelFormatGUID targetFormat = format == StandardImageFormat::Jpeg
        ? GUID_WICPixelFormat24bppBGR
        : GUID_WICPixelFormat32bppBGRA;
    result = frame->SetPixelFormat(&targetFormat);
    if (Failed(result, L"Could not set output pixel format", error)) return false;

    ComObject<IWICBitmap> bitmap;
    result = factory->CreateBitmapFromMemory(
        image.width,
        image.height,
        GUID_WICPixelFormat32bppRGBA,
        static_cast<UINT>(stride64),
        static_cast<UINT>(size64),
        const_cast<BYTE*>(image.pixels.data()),
        bitmap.put());
    if (Failed(result, L"Could not create source bitmap", error)) return false;

    ComObject<IWICFormatConverter> converter;
    result = factory->CreateFormatConverter(converter.put());
    if (Failed(result, L"Could not create output format converter", error)) return false;

    result = converter->Initialize(
        bitmap.get(),
        targetFormat,
        WICBitmapDitherTypeNone,
        nullptr,
        0.0,
        WICBitmapPaletteTypeCustom);
    if (Failed(result, L"Could not prepare pixels for output", error)) return false;

    result = frame->WriteSource(converter.get(), nullptr);
    if (Failed(result, L"Could not write image pixels", error)) return false;

    result = frame->Commit();
    if (Failed(result, L"Could not finish output frame", error)) return false;
    result = encoder->Commit();
    if (Failed(result, L"Could not finish output file", error)) return false;
    return true;
}
