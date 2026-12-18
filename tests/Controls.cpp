#include "../src/runtime/LegalViewer.h"
#include <iostream>

int main() {
    using namespace sq;
    SetConsoleOutputCP(CP_UTF8);
    Path file;
    try {
        Com com;
        ui::Application application;
        ui::Window window("Test");
        Project p;
        p.id = "SQ.ControlTest";
        p.name = "示例";
        p.publisher = "SQ";
        p.entry = "HelloNina.exe";
        p.source = module().parent_path() / "publish";
        p.output = module().parent_path() / "dist" / "Test.exe";
        p.installFolder = L"工具\\テスト";
        p.licenseText = "第一行\n" + std::string(70000, 'a') + "\n最后一行";
        p.agreementText = "用户协议\n利用規約";
        // 两个不同颜色的像素，测试非正方形图片。
        p.iconData = "iVBORw0KGgoAAAANSUhEUgAAAAIAAAABCAYAAAD0In+KAAAAAXNSR0IArs4c6QAAAARnQU1BAACxjwv8"
                     "YQUAAAAJcEhZcwAADsMAAA7DAcdvqGQAAAARSURBVBhXY7gjYvOfoaHhPwARVwQrm/P4kwAAAABJRU5ErkJggg==";
        file = uniquePath(module().parent_path()).wstring() + L".ninainstaller";
        save(p, file);
        auto read = load(file);
        require(metadata(p) == metadata(read) && p.source == read.source && p.output == read.output,
                "项目保存后内容改变");
        checkWin(DeleteFileW(file.c_str()), file);
        file.clear();

        IconView icon(window, 10, 10);
        icon.set(read.iconData);
        auto child = FindWindowExW(static_cast<HWND>(ui::native::handle(window)), nullptr, L"STATIC", nullptr);
        require(child && SendMessageW(child, STM_GETIMAGE, IMAGE_ICON, 0) != 0, "图标未显示");
        icon.visible(false);
        require(!(GetWindowLongW(child, GWL_STYLE) & WS_VISIBLE), "图标未隐藏");
        icon.set({});
        require(!SendMessageW(child, STM_GETIMAGE, IMAGE_ICON, 0), "图标未清空");
        for (auto doc : {&read.licenseText, &read.agreementText}) {
            LegalViewer viewer("条款", *doc);
            auto edit = static_cast<HWND>(ui::native::handle(viewer.contents));
            auto flags = GetWindowLongW(edit, GWL_STYLE);
            require((flags & ES_READONLY) && (flags & WS_VSCROLL) && viewer.contents.enabled() &&
                    viewer.contents.text() == *doc, "只读条款显示异常");
        }
        std::cout << "PASS project round-trip, NinaUI icon and read-only documents\n";
        return ok;
    } catch (const std::exception& e) {
        if (!file.empty()) DeleteFileW(file.c_str());
        std::cerr << message(e) << '\n';
        return errorCode(e);
    }
}
