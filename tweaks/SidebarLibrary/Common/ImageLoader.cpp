#include "ImageLoader.h"

#define NOMINMAX
#include <windows.h>
#include <objidl.h>
#include <shobjidl.h>
#include <wincodec.h>
#include <gdiplus.h>

#include <algorithm>
#include <cstring>

#include <winrt/Windows.Storage.Streams.h>
#include <robuffer.h>

namespace muxmi = winrt::Microsoft::UI::Xaml::Media::Imaging;

namespace SL {
namespace {

void EnsureGdiPlus() {
    static ULONG_PTR s_token = 0;
    if (!s_token) {
        Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&s_token, &input, nullptr);
    }
}

bool DecodeFromSource(IWICImagingFactory* factory, IWICBitmapSource* frame, int maxDim,
                      int& outW, int& outH, std::vector<uint8_t>& outBgra) {
    UINT w = 0, h = 0;
    if (FAILED(frame->GetSize(&w, &h)) || w == 0 || h == 0) return false;
    UINT tw = w, th = h;
    if (maxDim > 0 && (static_cast<int>(w) > maxDim || static_cast<int>(h) > maxDim)) {
        double scale = std::min(static_cast<double>(maxDim) / w, static_cast<double>(maxDim) / h);
        tw = std::max<UINT>(1, static_cast<UINT>(w * scale));
        th = std::max<UINT>(1, static_cast<UINT>(h * scale));
    }
    winrt::com_ptr<IWICBitmapSource> src;
    src.copy_from(frame);
    if (tw != w || th != h) {
        winrt::com_ptr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(factory->CreateBitmapScaler(scaler.put())) &&
            SUCCEEDED(scaler->Initialize(frame, tw, th, WICBitmapInterpolationModeFant))) {
            src = scaler.as<IWICBitmapSource>();
        }
    }
    winrt::com_ptr<IWICFormatConverter> conv;
    if (FAILED(factory->CreateFormatConverter(conv.put()))) return false;
    if (FAILED(conv->Initialize(src.get(), GUID_WICPixelFormat32bppPBGRA,
                                WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        return false;
    }
    outW = static_cast<int>(tw);
    outH = static_cast<int>(th);
    outBgra.resize(static_cast<size_t>(tw) * static_cast<size_t>(th) * 4);
    if (FAILED(conv->CopyPixels(nullptr, tw * 4, static_cast<UINT>(outBgra.size()), outBgra.data()))) {
        outBgra.clear();
        return false;
    }
    return true;
}

bool HBitmapToBgra(HBITMAP hbm, int& outW, int& outH, std::vector<uint8_t>& outBgra) {
    BITMAP bm{};
    if (!GetObjectW(hbm, sizeof(bm), &bm) || bm.bmWidth <= 0 || bm.bmHeight <= 0) return false;
    outW = bm.bmWidth;
    outH = bm.bmHeight;
    outBgra.resize(static_cast<size_t>(outW) * static_cast<size_t>(outH) * 4);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = outW;
    bi.bmiHeader.biHeight = -outH; // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    HDC hdc = GetDC(nullptr);
    int rows = GetDIBits(hdc, hbm, 0, static_cast<UINT>(outH), outBgra.data(), &bi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, hdc);
    if (rows == 0) { outBgra.clear(); return false; }
    // Ensure alpha is non-zero if a source returned all zeros in alpha channel.
    bool anyAlpha = false;
    for (size_t i = 3; i < outBgra.size(); i += 4) {
        if (outBgra[i] != 0) { anyAlpha = true; break; }
    }
    if (!anyAlpha) {
        for (size_t i = 3; i < outBgra.size(); i += 4) outBgra[i] = 255;
    }
    return true;
}

} // namespace

bool DecodeImageBytes(const uint8_t* data, size_t size, int maxDim,
                      int& outW, int& outH, std::vector<uint8_t>& outBgra) {
    if (!data || size == 0) return false;
    winrt::com_ptr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(factory.put())))) {
        return false;
    }
    winrt::com_ptr<IWICStream> stream;
    if (FAILED(factory->CreateStream(stream.put()))) return false;
    if (FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(data), static_cast<DWORD>(size)))) return false;
    winrt::com_ptr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromStream(stream.get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.put()))) {
        return false;
    }
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.put()))) return false;
    return DecodeFromSource(factory.get(), frame.get(), maxDim, outW, outH, outBgra);
}

bool DecodeImageFile(const std::wstring& path, int maxDim,
                     int& outW, int& outH, std::vector<uint8_t>& outBgra) {
    if (path.empty()) return false;
    winrt::com_ptr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(factory.put())))) {
        return false;
    }
    winrt::com_ptr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                  WICDecodeMetadataCacheOnDemand, decoder.put()))) {
        return false;
    }
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.put()))) return false;
    return DecodeFromSource(factory.get(), frame.get(), maxDim, outW, outH, outBgra);
}

bool ShellThumbnailBgra(const std::wstring& path, int size, bool thumbnailOnly,
                        int& outW, int& outH, std::vector<uint8_t>& outBgra) {
    if (path.empty()) return false;
    winrt::com_ptr<IShellItemImageFactory> factory;
    HRESULT hr = SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(factory.put()));
    if (FAILED(hr) || !factory) return false;
    SIZE sz{size, size};
    SIIGBF flags = SIIGBF_RESIZETOFIT | (thumbnailOnly ? SIIGBF_THUMBNAILONLY : SIIGBF_BIGGERSIZEOK);
    HBITMAP hbm = nullptr;
    hr = factory->GetImage(sz, flags, &hbm);
    if (FAILED(hr) || !hbm) return false;
    bool ok = HBitmapToBgra(hbm, outW, outH, outBgra);
    DeleteObject(hbm);
    return ok;
}

bool QueryImageSize(const std::wstring& path, int& outW, int& outH) {
    outW = outH = 0;
    winrt::com_ptr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(factory.put())))) {
        return false;
    }
    winrt::com_ptr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                  WICDecodeMetadataCacheOnDemand, decoder.put()))) {
        return false;
    }
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.put()))) return false;
    UINT w = 0, h = 0;
    if (FAILED(frame->GetSize(&w, &h)) || w == 0 || h == 0) return false;
    outW = static_cast<int>(w);
    outH = static_cast<int>(h);
    return true;
}

muxmi::WriteableBitmap CreateWriteableBitmap(int width, int height, const uint8_t* bgra) {
    muxmi::WriteableBitmap wb(width, height);
    if (bgra && width > 0 && height > 0) {
        auto buf = wb.PixelBuffer();
        auto access = buf.as<Windows::Storage::Streams::IBufferByteAccess>();
        uint8_t* dst = nullptr;
        if (SUCCEEDED(access->Buffer(&dst)) && dst) {
            std::memcpy(dst, bgra, static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
        }
        wb.Invalidate();
    }
    return wb;
}

bool EncodeBgraToPng(int width, int height, const uint8_t* bgra, std::vector<uint8_t>& outPng) {
    outPng.clear();
    if (!bgra || width <= 0 || height <= 0) return false;
    EnsureGdiPlus();
    Gdiplus::Bitmap bmp(width, height, width * 4, PixelFormat32bppPARGB, const_cast<BYTE*>(bgra));
    if (bmp.GetLastStatus() != Gdiplus::Ok) return false;
    UINT num = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&num, &size);
    if (size == 0) return false;
    std::vector<uint8_t> infoBuf(size);
    auto* info = reinterpret_cast<Gdiplus::ImageCodecInfo*>(infoBuf.data());
    Gdiplus::GetImageEncoders(num, size, info);
    CLSID clsid{};
    bool found = false;
    for (UINT i = 0; i < num; ++i) {
        if (wcscmp(info[i].MimeType, L"image/png") == 0) { clsid = info[i].Clsid; found = true; break; }
    }
    if (!found) return false;
    IStream* stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))) return false;
    bool ok = bmp.Save(stream, &clsid, nullptr) == Gdiplus::Ok;
    if (ok) {
        HGLOBAL hg = nullptr;
        if (SUCCEEDED(GetHGlobalFromStream(stream, &hg))) {
            SIZE_T sz = GlobalSize(hg);
            void* ptr = GlobalLock(hg);
            if (ptr && sz > 0) outPng.assign(static_cast<uint8_t*>(ptr), static_cast<uint8_t*>(ptr) + sz);
            GlobalUnlock(hg);
        }
    }
    stream->Release();
    return !outPng.empty();
}

} // namespace SL
