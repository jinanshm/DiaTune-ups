#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include <winrt/Microsoft.UI.Xaml.Media.Imaging.h>

namespace SL {

// Decodes raw image bytes (PNG/JPEG/BMP/GIF/WebP/ICO) to a BGRA8 premultiplied pixel buffer.
bool DecodeImageBytes(const uint8_t* data, size_t size, int maxDim,
                      int& outW, int& outH, std::vector<uint8_t>& outBgra);

// Decodes an image file from disk to a BGRA8 premultiplied pixel buffer.
bool DecodeImageFile(const std::wstring& path, int maxDim,
                     int& outW, int& outH, std::vector<uint8_t>& outBgra);

// Gets a Windows Shell thumbnail or file icon for any file path (supports video thumbnails!).
bool ShellThumbnailBgra(const std::wstring& path, int size, bool thumbnailOnly,
                        int& outW, int& outH, std::vector<uint8_t>& outBgra);

// Gets natural image dimensions without decoding full pixels.
bool QueryImageSize(const std::wstring& path, int& outW, int& outH);

// Converts a BGRA8 premultiplied pixel buffer to a WinUI WriteableBitmap.
winrt::Microsoft::UI::Xaml::Media::Imaging::WriteableBitmap
CreateWriteableBitmap(int width, int height, const uint8_t* bgra);

// Encodes BGRA8 pixels to PNG bytes.
bool EncodeBgraToPng(int width, int height, const uint8_t* bgra, std::vector<uint8_t>& outPng);

} // namespace SL
