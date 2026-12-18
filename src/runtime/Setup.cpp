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
int setup(const Project& p, Options options) {
    ui::Application application;
    // 仅为随包提供的文档分配空间，不随高级选项的展开隐藏必选项。
    const bool hasLicense = !p.licenseText.empty(), hasAgreement = !p.agreementText.empty();
    const int actionY = 303 + 43 * (int(hasLicense) + int(hasAgreement));
    ui::Window window({p.name + " Setup", {596, actionY + 118}, false});
    IconView icon(window, 26, 22);
    icon.set(p.iconData);
    ui::TextBox path(window, utf8(options.directory));
    path.position(26, 147).size(p.allowCustom ? 444 : 544, 32).enabled(p.allowCustom);
    ui::Button browse(window, "浏览…");
    browse.position(480, 147).size(90, 32);
    browse.visible(p.allowCustom);
    style(browse);
    ui::Button advanced(window, "高级安装选项  +");
    advanced.position(26, 224).size(180, 32);
    style(advanced);
    ui::CheckBox start(window, "开始菜单快捷方式"), desktop(window, "桌面快捷方式");
    start.position(26, 262).size(210, 24).checked(options.startMenu).hide();
    desktop.position(268, 262).size(180, 24).checked(options.desktop).hide();
    ui::Button viewLicense(window, "查看许可证"), viewAgreement(window, "查看用户协议");
    int agreementY = hasLicense ? 340 : 297;
    viewLicense.position(26, 297).size(140, 32).visible(hasLicense);
    viewAgreement.position(26, agreementY).size(140, 32).visible(hasAgreement);
    style(viewLicense);
    style(viewAgreement);
    ui::CheckBox acceptLicense(window, "我已阅读并接受许可证");
    ui::CheckBox acceptAgreement(window, "我已阅读并接受用户协议");
    acceptLicense.position(186, 301).size(384, 24).visible(hasLicense);
    acceptAgreement.position(186, agreementY + 4).size(384, 24).visible(hasAgreement);
    std::unique_ptr<LegalViewer> viewer;
    window.on_close([&] { application.quit(); });
    ui::ProgressBar bar(window);
    bar.position(26, 269).size(544, 8).hide();
    ui::Label status(window, "");
    status.position(26, 228).size(544, 28).hide();
    ui::Button action(window, "立即安装");
    action.position(26, actionY).size(544, 48);
    style(action, true);
    bool expanded = false, complete = false;
    int code = cancelled;
    Task task;
    auto accepted = [&] {
        return (!hasLicense || acceptLicense.checked()) && (!hasAgreement || acceptAgreement.checked());
    };
    auto updateAcceptance = [&] { action.enabled(accepted()); };
    updateAcceptance();
    acceptLicense.enabled(false);
    acceptAgreement.enabled(false);
    acceptLicense.on_change(updateAcceptance);
    acceptAgreement.on_change(updateAcceptance);
    auto review = [&](const std::string& title, const std::string& body, ui::CheckBox& accept) {
        try {
            viewer = std::make_unique<LegalViewer>(title, body);
            viewer->window.show();
            accept.enabled(true);
        } catch (const std::exception& e) { ui::message(window, title, message(e)); }
    };
    viewLicense.on_click([&] { review("软件许可证", p.licenseText, acceptLicense); });
    viewAgreement.on_click([&] { review("用户协议", p.agreementText, acceptAgreement); });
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
        start.visible(expanded);
        desktop.visible(expanded);
        advanced.text(expanded ? "收起安装选项  -" : "高级安装选项  +");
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
        browse.hide();
        advanced.hide();
        start.hide();
        desktop.hide();
        viewer.reset();
        viewLicense.hide();
        viewAgreement.hide();
        acceptLicense.hide();
        acceptAgreement.hide();
        bar.show();
        status.show();
        action.text("取消安装");
        action.enabled(true);
        task.start([options](const Progress& progress) { install(options, progress); });
    });
    ui::start_timer(65, [&] {
        try {
            if (!task.poll(bar, status)) return;
            complete = true;
            code = ok;
            status.text("安装完成");
            action.text("启动应用").enabled(true);
            if (p.launch) {
                auto exe = options.directory / p.entry;
                if (INT_PTR(ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, exe.parent_path().c_str(), SW_SHOW)) > 32)
                    application.quit();
            }
        } catch (const std::exception& e) {
            code = errorCode(e);
            action.text("重新安装").enabled(true);
            path.enabled(p.allowCustom);
            browse.visible(p.allowCustom);
            bar.hide();
            status.hide();
            advanced.show();
            start.visible(expanded);
            desktop.visible(expanded);
            viewLicense.visible(hasLicense);
            viewAgreement.visible(hasAgreement);
            acceptLicense.visible(hasLicense);
            acceptAgreement.visible(hasAgreement);
            updateAcceptance();
            if (code != cancelled) ui::message(window, "安装失败", message(e));
        }
    });
    window.on_paint([&](ui::Canvas& c) {
        c.fill_rect({{0, 0}, {596, actionY + 118}}, ui::colors::white);
        if (p.iconData.empty()) brand(c, 26, 22);
        text(c, 105, 20, 460, p.name, 23, ink, true);
        text(c, 106, 58, 460, p.version + "   ·   x64   /   " + p.publisher, 14, gray);
        c.draw_line({26, 103}, {570, 103}, line);
        text(c, 26, 117, 300, "安装位置");
        text(c, 26, 186, 540, "仅为当前用户安装，无需管理员权限", 13, {44, 112, 86});
        c.draw_line({26, actionY + 67}, {570, actionY + 67}, line);
        text(c, 26, actionY + 81, 520, "SQInstallerCreator    /    NinaUI", 13, gray);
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
        Options options{defaultDirectory(p), {}, p.desktop, p.startMenu};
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
        require(p.allowCustom || equal(options.directory, defaultDirectory(p)), "此项目禁止更改安装路径");
        if (!silent) {
            Com com;
            return setup(p, options);
        }
        install(options);
        return ok;
    } catch (const std::exception& e) {
        if (!silent) displayError(e);
        return errorCode(e);
    }
}
