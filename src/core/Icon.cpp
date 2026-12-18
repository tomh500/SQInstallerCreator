#include "SQ/Internal.h"
#include <wincrypt.h>
#include <wincodec.h>
#include <wrl/client.h>

namespace sq {
// 只使用系统内置解码器。先限制文件和图像尺寸，再按比例缩放到预览控件的物理像素。
std::vector<BYTE> iconPixels(const std::string& encoded, int edge, bool premultiplied) {
    Com com;
    DWORD bytes{};
    constexpr auto format = CRYPT_STRING_BASE64 | CRYPT_STRING_STRICT;
    require(encoded.size() <= 6 * 1024 * 1024 && !encoded.contains('\0') &&
            CryptStringToBinaryA(encoded.c_str(), 0, format, nullptr, &bytes, nullptr, nullptr) &&
            bytes && bytes <= 4 * 1024 * 1024, "图标须为有效的 Base64，解码后不超过 4 MiB");
    std::vector<BYTE> data(bytes);
    require(CryptStringToBinaryA(encoded.c_str(), 0, format, data.data(), &bytes, nullptr, nullptr),
            "图标 Base64 解码失败");
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    const auto& codec = data[0] == 0x89 ? CLSID_WICPngDecoder :
                        data[0] == 0xff ? CLSID_WICJpegDecoder : CLSID_WICBmpDecoder;
    require(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&factory))) &&
            SUCCEEDED(factory->CreateStream(&stream)) &&
            SUCCEEDED(stream->InitializeFromMemory(data.data(), bytes)) &&
            SUCCEEDED(CoCreateInstance(codec, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&decoder))) &&
            SUCCEEDED(decoder->Initialize(stream.Get(), WICDecodeMetadataCacheOnDemand)) &&
            SUCCEEDED(decoder->GetFrame(0, &frame)), "无法解码 PNG、JPEG 或 BMP 图标");
    UINT width{}, height{};
    require(SUCCEEDED(frame->GetSize(&width, &height)) && width && height &&
            width <= 4096 && height <= 4096, "图标尺寸须在 1 至 4096 像素之间");
    require(edge > 0 && edge <= 512, "输出图标尺寸错误");
    auto side = UINT(edge);
    auto w = std::max(1u, width * side / std::max(width, height));
    auto h = std::max(1u, height * side / std::max(width, height));
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICFormatConverter> converter;
    require(SUCCEEDED(factory->CreateBitmapScaler(&scaler)) &&
            SUCCEEDED(scaler->Initialize(frame.Get(), w, h, WICBitmapInterpolationModeFant)) &&
            SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
            SUCCEEDED(converter->Initialize(scaler.Get(), premultiplied ? GUID_WICPixelFormat32bppPBGRA : GUID_WICPixelFormat32bppBGRA,
                WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)), "不支持的图标像素格式");
    std::vector<BYTE> pixels(side * side * 4);
    auto offset = ((side - h) / 2 * side + (side - w) / 2) * 4;
    require(SUCCEEDED(converter->CopyPixels(nullptr, side * 4, UINT(pixels.size()) - offset,
                                          pixels.data() + offset)), "无法读取图标像素");
    return pixels;
}
Icon makeIcon(const std::string& encoded, int edge) {
    if (encoded.empty()) return {};
    auto pixels = iconPixels(encoded, edge, true);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = edge;
    info.bmiHeader.biHeight = -edge;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits{};
    using Bitmap = std::unique_ptr<std::remove_pointer_t<HBITMAP>, decltype(&DeleteObject)>;
    Bitmap color(CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0), DeleteObject);
    Bitmap mask(CreateBitmap(edge, edge, 1, 1, nullptr), DeleteObject);
    require(color && mask && bits, "图标位图创建失败", ioError);
    std::memcpy(bits, pixels.data(), pixels.size());
    ICONINFO iconInfo{TRUE, 0, 0, mask.get(), color.get()};
    Icon icon(CreateIconIndirect(&iconInfo));
    require(bool(icon), "图标创建失败", ioError);
    return icon;
}
}
