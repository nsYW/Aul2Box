#include "wic_loader.hpp"

#include <objbase.h>
#include <wincodec.h>

namespace mesh3d {

namespace {

using Microsoft::WRL::ComPtr;

static constexpr GUID kClsidWicFactory = {
    0xcacaf262u, 0x9370u, 0x4615u, { 0xa1u, 0x3bu, 0x9fu, 0x55u, 0x39u, 0xdau, 0x4cu, 0x0au }
};
static constexpr GUID kGuidWicRgba32 = {
    0xf5c7ad2du, 0x6a8du, 0x43ddu, { 0xa7u, 0xa8u, 0xa2u, 0x99u, 0x35u, 0x26u, 0x1au, 0xe9u }
};

static constexpr UINT kMaxTextureDim = 4096u;

class ScopedComInit {
public:
    ScopedComInit() noexcept {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(hr)) {
            m_should_uninit = true;
        }
    }
    ~ScopedComInit() noexcept {
        if (m_should_uninit) {
            CoUninitialize();
        }
    }
    ScopedComInit(const ScopedComInit&) = delete;
    ScopedComInit& operator=(const ScopedComInit&) = delete;

private:
    bool m_should_uninit = false;
};

bool decode_frame_to_rgba(IWICImagingFactory* factory, IWICBitmapDecoder* decoder, CpuTextureData& out, bool srgb) {
    if (!factory || !decoder) return false;

    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.GetAddressOf())) || !frame) {
        return false;
    }

    UINT w = 0, h = 0;
    if (FAILED(frame->GetSize(&w, &h)) || w == 0 || h == 0) {
        return false;
    }

    ComPtr<IWICBitmapSource> source = frame;
    if (w > kMaxTextureDim || h > kMaxTextureDim) {
        double scale = static_cast<double>(kMaxTextureDim) / static_cast<double>((std::max)(w, h));
        UINT nw = (std::max)(1u, static_cast<UINT>(w * scale));
        UINT nh = (std::max)(1u, static_cast<UINT>(h * scale));
        ComPtr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(factory->CreateBitmapScaler(scaler.GetAddressOf())) &&
            SUCCEEDED(scaler->Initialize(source.Get(), nw, nh, WICBitmapInterpolationModeFant))) {
            source = scaler;
            w = nw;
            h = nh;
        } else {
            return false;
        }
    }

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(converter.GetAddressOf())) || !converter) {
        return false;
    }
    if (FAILED(converter->Initialize(
            source.Get(),
            kGuidWicRgba32,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0,
            WICBitmapPaletteTypeCustom))) {
        return false;
    }

    uint64_t stride64 = static_cast<uint64_t>(w) * 4ULL;
    uint64_t total64  = stride64 * static_cast<uint64_t>(h);
    if (stride64 > 0x7FFFFFFFULL || total64 > 128ULL * 1024ULL * 1024ULL) {
        return false;
    }

    out.width  = static_cast<uint32_t>(w);
    out.height = static_cast<uint32_t>(h);
    out.srgb   = srgb;
    out.rgba8.resize(static_cast<size_t>(total64));

    if (FAILED(converter->CopyPixels(
            nullptr,
            static_cast<UINT>(stride64),
            static_cast<UINT>(total64),
            out.rgba8.data()))) {
        out.rgba8.clear();
        out.width = out.height = 0;
        return false;
    }
    return true;
}

}

bool decode_image_wic_file(const std::wstring& path, CpuTextureData& out, bool srgb) {
    out = CpuTextureData{};
    if (path.empty()) return false;

    ScopedComInit com;
    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(
        kClsidWicFactory, nullptr, CLSCTX_INPROC_SERVER,
        __uuidof(IWICImagingFactory), reinterpret_cast<void**>(factory.GetAddressOf()));
    if (FAILED(hr) || !factory) return false;

    ComPtr<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromFilename(
        path.c_str(), nullptr, GENERIC_READ,
        WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf());
    if (FAILED(hr) || !decoder) return false;

    return decode_frame_to_rgba(factory.Get(), decoder.Get(), out, srgb);
}

bool decode_image_wic_memory(const uint8_t* data, size_t size, CpuTextureData& out, bool srgb) {
    out = CpuTextureData{};
    if (!data || size == 0 || size > 64ULL * 1024ULL * 1024ULL) return false;

    ScopedComInit com;
    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(
        kClsidWicFactory, nullptr, CLSCTX_INPROC_SERVER,
        __uuidof(IWICImagingFactory), reinterpret_cast<void**>(factory.GetAddressOf()));
    if (FAILED(hr) || !factory) return false;

    ComPtr<IWICStream> stream;
    if (FAILED(factory->CreateStream(stream.GetAddressOf())) || !stream) return false;

    if (FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(data), static_cast<DWORD>(size)))) {
        return false;
    }

    ComPtr<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromStream(
        stream.Get(), nullptr,
        WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf());
    if (FAILED(hr) || !decoder) return false;

    return decode_frame_to_rgba(factory.Get(), decoder.Get(), out, srgb);
}

}
