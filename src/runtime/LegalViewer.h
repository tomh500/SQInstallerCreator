#pragma once
#include "SetupAppearance.h"

namespace sq {
struct LegalViewer {
    SetupIcons icons;
    ui::Window window;
    ui::TextBox contents;
    ui::Button close;
    LegalViewer(const std::string& title, const std::string& text)
        : window({title, {680, 520}, false}),
          contents(window, ui::WidgetOptions{.position = {20, 20}, .size = {640, 430},
                                             .multiline = true}),
          close(window, "关闭") {
        icons.apply(window);
        // NinaUI 已处理换行与滚动。仅设只读，保留键盘操作与复制能力。
        auto edit = static_cast<HWND>(ui::native::handle(contents));
        // 长文档通过 WM_SETTEXT 载入，避免 CreateWindowExW 初始标题的长度限制。
        SendMessageW(edit, EM_SETLIMITTEXT, 4 * 1024 * 1024, 0);
        contents.text(text);
        require(SendMessageW(edit, EM_SETREADONLY, TRUE, 0) != 0, "无法打开只读条款", ioError);
        close.position(560, 468).size(100, 34);
        style(close);
        close.on_click([this] { window.destroy(); });
    }
};
}
