#include "SQ/UI.h"
#include "LegalViewer.h"
#include <wrl/client.h>

namespace sq {
namespace {
Path chooseDirectory(ui::Window& window, const Path& initial) {
    Microsoft::WRL::ComPtr<IFileDialog> dialog;
    require(SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&dialog))), "无法打开文件夹选择器", ioError);
    DWORD flags{};
    require(SUCCEEDED(dialog->GetOptions(&flags)) &&
            SUCCEEDED(dialog->SetOptions(flags | FOS_FORCEFILESYSTEM | FOS_PICKFOLDERS | FOS_NOCHANGEDIR)) &&
            SUCCEEDED(dialog->SetTitle(L"选择安装位置的父文件夹，将在其中创建应用目录")),
            "无法设置目录选择器", ioError);
    Microsoft::WRL::ComPtr<IShellItem> folder;
    if (!initial.empty() && SUCCEEDED(SHCreateItemFromParsingName(initial.c_str(), nullptr, IID_PPV_ARGS(&folder))))
        dialog->SetFolder(folder.Get());
    auto resultCode = dialog->Show(static_cast<HWND>(ui::native::handle(window)));
    if (resultCode == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    require(SUCCEEDED(resultCode), "无法选择安装目录", ioError);
    Microsoft::WRL::ComPtr<IShellItem> result;
    PWSTR selected{};
    require(SUCCEEDED(dialog->GetResult(&result)) &&
            SUCCEEDED(result->GetDisplayName(SIGDN_FILESYSPATH, &selected)), "无法读取所选目录", ioError);
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> holder(selected, CoTaskMemFree);
    return selected;
}
int setup(const Project& p, Options options, const PreviousInstall* previous) {
    ui::Application application;
    const bool custom = !previous && p.allowCustom;
    const bool blocked = previous && previous->comparison < 0;
    const std::string mode = !previous ? "安装" : previous->comparison > 0 ? "更新" : "修复";
    const std::string caption = blocked ? "已安装更高版本" : "立即" + mode;
    std::string hint = "仅为当前用户安装，无需管理员权限";
    if (previous) {
        hint = "当前版本 " + previous->manifest.app.version;
        hint += blocked ? "   ·   不允许降级" : previous->comparison ? "   ·   将保留个人配置" : "   ·   可修复程序文件";
    }
    // 仅为随包提供的文档分配空间，不随高级选项的展开隐藏必选项。
    const bool hasLicense = !p.licenseText.empty(), hasAgreement = !p.agreementText.empty();
    constexpr int top = 218, row = 42, footer = 110;
    int actionY = top + row * (1 + int(hasLicense) + int(hasAgreement)) + 4;
    SetupIcons icons;
    ui::Window window({p.name + " Setup", {596, actionY + footer}, false});
    icons.apply(window);
    SetWindowSubclass(static_cast<HWND>(ui::native::handle(window)), setupColors, 1, 0);
    IconView icon(window, 26, 22);
    icon.set(p.iconData);
    ui::TextBox path(window, utf8(options.directory));
    path.position(26, 147).size(custom ? 444 : 544, 32).enabled(custom);
    ui::Button browse(window, "浏览…");
    browse.position(480, 147).size(90, 32);
    browse.visible(custom);
    style(browse);
    ui::Button advanced(window, "高级安装选项  +");
    advanced.position(26, top).size(158, 34);
    style(advanced);
    ui::CheckBox start(window, "开始菜单快捷方式"), desktop(window, "桌面快捷方式");
    start.position(26, top + row).size(210, 24).checked(options.startMenu);
    desktop.position(268, top + row).size(180, 24).checked(options.desktop);
    ui::Button viewLicense(window, "查看软件许可证"), viewAgreement(window, "查看" + p.agreementTitle);
    style(viewLicense);
    style(viewAgreement);
    ui::CheckBox acceptLicense(window, "我同意软件许可证");
    ui::CheckBox acceptAgreement(window, "我同意" + p.agreementTitle);
    std::unique_ptr<LegalViewer> viewer;
    window.on_close([&] { application.quit(); });
    ui::ProgressBar bar(window);
    bar.position(26, 256).size(544, 8).hide();
    ui::Label status(window, "");
    status.position(26, top).size(544, 28).hide();
    ui::Button action(window, caption);
    style(action, true);
    bool expanded = false, complete = false;
    auto layout = [&](bool installing) {
        path.size(!installing && custom ? 444 : 544, 32);
        browse.visible(!installing && custom);
        advanced.visible(!installing);
        start.visible(!installing && expanded);
        desktop.visible(!installing && expanded);
        bar.visible(installing);
        status.visible(installing);
        int y = top + row + (expanded ? 32 : 0);
        auto document = [&](bool present, ui::Button& view, ui::CheckBox& accept) {
            view.visible(!installing && present);
            accept.visible(!installing && present);
            if (!present || installing) return;
            view.position(26, y).size(158, 34);
            accept.position(200, y + 5).size(370, 24);
            y += row;
        };
        document(hasLicense, viewLicense, acceptLicense);
        document(hasAgreement, viewAgreement, acceptAgreement);
        actionY = installing ? 282 : y + 4;
        action.position(26, actionY).size(544, 46);
        window.size(596, actionY + footer);
        window.redraw();
    };
    layout(false);
    int code = blocked ? conflict : cancelled;
    Task task;
    auto accepted = [&] {
        return !blocked && (!hasLicense || acceptLicense.checked()) && (!hasAgreement || acceptAgreement.checked());
    };
    auto updateAcceptance = [&] { action.enabled(accepted()); };
    updateAcceptance();
    acceptLicense.on_change(updateAcceptance);
    acceptAgreement.on_change(updateAcceptance);
    auto review = [&](const std::string& title, const std::string& body) {
        try {
            viewer = std::make_unique<LegalViewer>(title, body);
            viewer->window.show();
        } catch (const std::exception& e) { ui::message(window, title, message(e)); }
    };
    viewLicense.on_click([&] { review("软件许可证", p.licenseText); });
    viewAgreement.on_click([&] { review(p.agreementTitle, p.agreementText); });
    browse.on_click([&] {
        try {
            auto selected = chooseDirectory(window, Path(wide(path.text())).parent_path());
            if (selected.empty()) return;
            auto target = selected / defaultDirectory(p).filename();
            checkTarget(target);
            path.text(utf8(target));
        } catch (const std::exception& e) { ui::message(window, "选择安装位置", message(e)); }
    });
    advanced.on_click([&] {
        expanded = !expanded;
        advanced.text(expanded ? "收起安装选项  -" : "高级安装选项  +");
        layout(false);
    });
    action.on_click([&] {
        if (complete) {
            auto exe = options.directory / p.entry;
            if (INT_PTR(ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, exe.parent_path().c_str(), SW_SHOW)) <= 32)
                ui::message(window, "启动失败", utf8(exe));
            else application.quit();
            return;
        }
        if (task.running()) {
            task.cancel();
            action.enabled(false);
            return;
        }
        if (!accepted()) return;
        try {
            options.directory = Path(wide(path.text())).make_preferred();
            checkTarget(options.directory);
        } catch (const std::exception& e) { ui::message(window, "安装位置", message(e)); return; }
        options.acceptedTerms = true;
        options.desktop = desktop.checked();
        options.startMenu = start.checked();
        path.enabled(false);
        viewer.reset();
        layout(true);
        action.text("取消" + mode);
        action.enabled(true);
        task.start([options](const Progress& progress) { install(options, progress); });
    });
    ui::start_timer(65, [&] {
        try {
            if (!task.poll(bar, status)) return;
            complete = true;
            code = ok;
            status.text(mode + "完成");
            action.text("启动应用").enabled(true);
            if (p.launch) {
                auto exe = options.directory / p.entry;
                if (INT_PTR(ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, exe.parent_path().c_str(), SW_SHOW)) > 32)
                    application.quit();
            }
        } catch (const std::exception& e) {
            code = errorCode(e);
            action.text("重试" + mode).enabled(true);
            path.enabled(custom);
            layout(false);
            updateAcceptance();
            if (code != cancelled) ui::message(window, mode + "失败", message(e));
        }
    });
    window.on_paint([&](ui::Canvas& c) {
        c.fill_rect({{0, 0}, {596, actionY + footer}}, ui::colors::white);
        if (p.iconData.empty()) brand(c, 26, 22);
        text(c, 105, 20, 460, p.name, 23, ink, true);
        text(c, 106, 58, 460, p.version + "   ·   x64   /   " + p.publisher, 14, gray);
        c.draw_line({26, 103}, {570, 103}, line);
        text(c, 26, 117, 300, "安装位置");
        text(c, 26, 186, 540, hint, 13, blocked ? rose : ui::Color{44, 112, 86});
        c.draw_line({26, actionY + 62}, {570, actionY + 62}, line);
        text(c, 26, actionY + 75, 520, "SQInstallerCreator    /    NinaUI", 13, gray);
    });
    window.show();
    application.run();
    return code;
}
}
}

int app(int, char**) {
    using namespace sq;
    bool silent = false;
    try {
        auto args = arguments();
        silent = std::ranges::find(args, L"--silent") != args.end();
        auto p = Package(module()).manifest.app;
        auto previous = findInstall(p);
        Options options{previous ? previous->root : defaultDirectory(p), {}, p.desktop, p.startMenu};
        if (previous) {
            const auto& links = previous->record.at("links");
            options.desktop = links.contains("desktop");
            options.startMenu = links.contains("startMenu");
        }
        for (size_t i = 0; i < args.size(); ++i) {
            if (args[i] == L"--silent") continue;
            if (args[i] == L"--accept-terms" && silent) { options.acceptedTerms = true; continue; }
            require(i + 1 < args.size(), "选项缺少参数");
            auto key = args[i];
            Path value = args[++i];
            require(!value.empty(), "路径不能为空");
            if (key == L"--directory") options.directory = value.make_preferred();
            else if (key == L"--log") options.log = fs::absolute(value).lexically_normal();
            else throw Error(invalid, "未知参数");
        }
        if (previous) require(equal(options.directory, previous->root), "升级或修复须使用原安装目录", conflict);
        else require(p.allowCustom || equal(options.directory, defaultDirectory(p)), "此项目禁止更改安装路径");
        if (!silent) {
            Com com;
            return setup(p, options, previous ? &*previous : nullptr);
        }
        install(options);
        return ok;
    } catch (const std::exception& e) {
        if (!silent) displayError(e);
        return errorCode(e);
    }
}
