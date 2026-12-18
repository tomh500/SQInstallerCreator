#pragma once
#include "SQ/Internal.h"

namespace sq {
inline void checkIconGroup(const Path& setup) {
    auto flags = LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE;
    std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(&FreeLibrary)> image(
        LoadLibraryExW(setup.c_str(), nullptr, flags), FreeLibrary);
    require(image && FindResourceW(image.get(), MAKEINTRESOURCEW(1), RT_MANIFEST), "丢失应用清单");
    auto group = FindResourceW(image.get(), MAKEINTRESOURCEW(setupIconId), RT_GROUP_ICON);
    require(group && SizeofResource(image.get(), group) == 6 + 10 * 14, "图标组大小不正确");
    auto data = static_cast<BYTE*>(LockResource(LoadResource(image.get(), group)));
    require(data && data[4] == 10, "图标组加载失败");
    for (int edge : {16, 20, 24, 32, 40, 48, 64, 96, 128, 256}) {
        int id = LookupIconIdFromDirectoryEx(data, TRUE, edge, edge, LR_DEFAULTCOLOR);
        auto entry = FindResourceW(image.get(), MAKEINTRESOURCEW(id), RT_ICON);
        require(entry != nullptr, "缺少图标资源");
        auto dib = static_cast<const BITMAPINFOHEADER*>(LockResource(LoadResource(image.get(), entry)));
        require(dib && dib->biWidth == edge && dib->biHeight == edge * 2 && dib->biBitCount == 32,
                "图标尺寸不正确");
    }
}

// 仅启动测试项目自行生成的包，按线程找窗口，避免影响桌面上其他安装器。
inline void checkPanel(const Project& p) {
    STARTUPINFOW startup{sizeof(STARTUPINFOW)};
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION process{};
    checkWin(CreateProcessW(p.output.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                            &startup, &process), p.output);
    Handle running(process.hProcess), thread(process.hThread);
    HWND mainWindow{};
    auto close = [&] {
        if (mainWindow) PostMessageW(mainWindow, WM_CLOSE, 0, 0);
        if (WaitForSingleObject(running.get(), 3000) == WAIT_TIMEOUT) {
            TerminateProcess(running.get(), cancelled);
            WaitForSingleObject(running.get(), 3000);
        }
    };
    try {
        require(WaitForInputIdle(running.get(), 10000) == 0, "安装器启动超时");
        EnumThreadWindows(process.dwThreadId, [](HWND hwnd, LPARAM out) -> BOOL {
            wchar_t title[128]{};
            GetWindowTextW(hwnd, title, 128);
            if (!std::wstring_view(title).ends_with(L" Setup")) return TRUE;
            *reinterpret_cast<HWND*>(out) = hwnd;
            return FALSE;
        }, reinterpret_cast<LPARAM>(&mainWindow));
        require(mainWindow && SendMessageW(mainWindow, WM_GETICON, ICON_SMALL, 0) &&
                SendMessageW(mainWindow, WM_GETICON, ICON_BIG, 0), "安装窗口缺少图标");
        auto control = [&](const std::wstring& label) {
            auto hwnd = FindWindowExW(mainWindow, nullptr, nullptr, label.c_str());
            require(hwnd && (GetWindowLongW(hwnd, GWL_STYLE) & WS_VISIBLE), "控件不可见: " + utf8(label));
            return hwnd;
        };
        auto rect = [](HWND hwnd) {
            RECT r{};
            GetWindowRect(hwnd, &r);
            return r;
        };
        auto action = control(L"立即安装"), advanced = control(L"高级安装选项  +");
        auto previous = rect(advanced);
        for (auto& title : {std::wstring(L"软件许可证"), wide(p.agreementTitle)}) {
            if ((title == L"软件许可证" ? p.licenseText : p.agreementText).empty()) continue;
            auto view = rect(control(L"查看" + title));
            auto check = control(L"我同意" + title);
            require(view.top > previous.bottom && view.top - previous.bottom < view.bottom - view.top &&
                    rect(check).left > view.right, "文档间距异常");
            require(IsWindowEnabled(check) && !IsWindowEnabled(action) &&
                    SendMessageW(check, BM_GETCHECK, 0, 0) == BST_UNCHECKED, "勾选初始状态异常");
            SendMessageW(check, BM_CLICK, 0, 0);
            previous = view;
        }
        require(IsWindowEnabled(action) && rect(action).top > previous.bottom, "无法直接勾选安装");
        auto before = rect(action).top;
        SendMessageW(advanced, BM_CLICK, 0, 0);
        require(rect(control(L"开始菜单快捷方式")).top > rect(advanced).bottom &&
                rect(action).top > before, "展开布局异常");
        SendMessageW(advanced, BM_CLICK, 0, 0);
        require(rect(action).top == before && IsWindowEnabled(action), "收起后布局或同意状态异常");
    } catch (...) { close(); throw; }
    close();
}
}
