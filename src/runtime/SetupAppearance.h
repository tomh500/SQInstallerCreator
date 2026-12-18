#pragma once
#include "SQ/UI.h"
#include <commctrl.h>
#pragma comment(lib, "comctl32.lib")

namespace sq {
// 原生复选框及透明图标的背景由父窗口提供，需与 NinaUI 画布同色。
inline LRESULT CALLBACK setupColors(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLORBTN) {
        auto dc = reinterpret_cast<HDC>(wp);
        SetBkMode(dc, TRANSPARENT);
        SetBkColor(dc, RGB(255, 255, 255));
        return reinterpret_cast<LRESULT>(GetStockObject(WHITE_BRUSH));
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

// WM_SETICON 不转移所有权。声明在窗口之前，使图标在窗口销毁后释放。
struct SetupIcons {
    Icon smallIcon, largeIcon;
    void apply(ui::Window& window) {
        auto hwnd = static_cast<HWND>(ui::native::handle(window));
        auto instance = GetModuleHandleW(nullptr);
        if (!FindResourceW(instance, MAKEINTRESOURCEW(setupIconId), RT_GROUP_ICON)) return;
        auto load = [&](int metric) {
            int size = GetSystemMetricsForDpi(metric, GetDpiForWindow(hwnd));
            return Icon(static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(setupIconId),
                                                      IMAGE_ICON, size, size, LR_DEFAULTCOLOR)));
        };
        smallIcon = load(SM_CXSMICON);
        largeIcon = load(SM_CXICON);
        if (smallIcon) SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(smallIcon.get()));
        if (largeIcon) SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(largeIcon.get()));
    }
};
}
