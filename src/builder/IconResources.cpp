#include "SQ/Internal.h"

namespace sq {
namespace {
constexpr WORD sizes[]{16, 20, 24, 32, 40, 48, 64, 96, 128, 256};

// RT_GROUP_ICON 的每项以 16 位资源 ID 结尾，和磁盘 ICO 的 32 位偏移不同。
#pragma pack(push, 2)
struct IconEntry {
    BYTE width, height, colors, reserved;
    WORD planes, depth;
    DWORD bytes;
    WORD id;
};
struct IconGroup {
    WORD reserved = 0, type = 1, count = std::size(sizes);
    IconEntry images[std::size(sizes)]{};
};
#pragma pack(pop)
static_assert(sizeof(IconGroup) == 6 + 14 * std::size(sizes));

std::vector<BYTE> iconDib(const std::string& encoded, int edge) {
    auto pixels = iconPixels(encoded, edge, false);
    BITMAPINFOHEADER header{};
    header.biSize = sizeof header;
    header.biWidth = edge;
    header.biHeight = edge * 2;
    header.biPlanes = 1;
    header.biBitCount = 32;
    // DIB 自下向上存放颜色，随后是每行按 DWORD 对齐的单色透明掩码。
    const int stride = edge * 4, maskStride = ((edge + 31) / 32) * 4;
    std::vector<BYTE> dib(sizeof header + pixels.size() + maskStride * edge);
    std::memcpy(dib.data(), &header, sizeof header);
    auto color = dib.data() + sizeof header;
    auto mask = color + pixels.size();
    for (int y = 0; y < edge; ++y) {
        auto src = pixels.data() + (edge - 1 - y) * stride;
        std::memcpy(color + y * stride, src, stride);
        for (int x = 0; x < edge; ++x)
            if (!src[x * 4 + 3]) mask[y * maskStride + x / 8] |= BYTE(0x80 >> (x % 8));
    }
    return dib;
}
}

void writeSetupIcons(const Path& runtime, const std::string& encoded) {
    IconGroup group;
    std::array<std::vector<BYTE>, std::size(sizes)> images;
    auto discard = [](HANDLE h) { EndUpdateResourceW(h, TRUE); };
    std::unique_ptr<void, decltype(discard)> update(BeginUpdateResourceW(runtime.c_str(), FALSE), discard);
    checkWin(update != nullptr, runtime);
    for (WORD i = 0; i < group.count; ++i) {
        auto& image = images[i];
        image = iconDib(encoded, sizes[i]);
        BYTE side = sizes[i] == 256 ? 0 : BYTE(sizes[i]);
        auto& entry = group.images[i];
        entry = {side, side, 0, 0, 1, 32, DWORD(image.size()), WORD(i + 1)};
        checkWin(UpdateResourceW(update.get(), RT_ICON, MAKEINTRESOURCEW(entry.id), 0,
                                 image.data(), entry.bytes), runtime);
    }
    checkWin(UpdateResourceW(update.get(), RT_GROUP_ICON, MAKEINTRESOURCEW(setupIconId), 0,
                             &group, sizeof group), runtime);
    checkWin(EndUpdateResourceW(update.release(), FALSE), runtime);
}
}
