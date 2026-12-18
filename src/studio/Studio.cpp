#include "SQ/UI.h"
#include "Files.h"
#include <wrl/client.h>
#include <wincrypt.h>
#include <commctrl.h>
#include <format>

namespace sq {
namespace {
enum class Pick { program, folder, project, saveProject, output, image, legal };

// NinaUI 负责窗口和控件。文件夹与另存为使用 Windows 原生文件对话框。
Path browse(ui::Window& window, Pick kind, const Path& initial = {}) {
    bool saving = kind == Pick::saveProject || kind == Pick::output;
    bool project = kind == Pick::project || kind == Pick::saveProject;
    bool image = kind == Pick::image;
    bool legal = kind == Pick::legal;
    Microsoft::WRL::ComPtr<IFileDialog> dialog;
    require(SUCCEEDED(CoCreateInstance(saving ? CLSID_FileSaveDialog : CLSID_FileOpenDialog,
        nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))), "无法打开系统文件选择器", ioError);
    DWORD flags{};
    dialog->GetOptions(&flags);
    dialog->SetOptions(flags | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | (kind == Pick::folder ? FOS_PICKFOLDERS : 0));
    COMDLG_FILTERSPEC filter = project ? COMDLG_FILTERSPEC{L"SQ 安装项目", L"*.ninainstaller"}
        : image ? COMDLG_FILTERSPEC{L"图片文件", L"*.png;*.jpg;*.jpeg;*.bmp"}
        : legal ? COMDLG_FILTERSPEC{L"许可与协议文本", L"*.txt;*.md;LICENSE;COPYING"}
        : COMDLG_FILTERSPEC{L"Windows 应用程序", L"*.exe"};
    if (kind != Pick::folder) {
        COMDLG_FILTERSPEC filters[] = {filter, {L"所有文件", L"*.*"}};
        dialog->SetFileTypes(legal ? 2 : 1, filters);
        if (saving) dialog->SetDefaultExtension(project ? L"ninainstaller" : L"exe");
    }
    if (saving) dialog->SetFileName(initial.filename().c_str());
    auto folder = kind == Pick::folder ? initial : initial.parent_path();
    Microsoft::WRL::ComPtr<IShellItem> directory;
    if (!folder.empty() && SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(&directory))))
        dialog->SetFolder(directory.Get());
    if (FAILED(dialog->Show(static_cast<HWND>(ui::native::handle(window))))) return {};
    Microsoft::WRL::ComPtr<IShellItem> result;
    PWSTR path{};
    require(SUCCEEDED(dialog->GetResult(&result)) && SUCCEEDED(result->GetDisplayName(SIGDN_FILESYSPATH, &path)),
            "无法读取所选路径");
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> holder(path, CoTaskMemFree);
    return Path(path);
}
std::string base64(const std::vector<unsigned char>& bytes) {
    DWORD count{};
    require(CryptBinaryToStringA(bytes.data(), DWORD(bytes.size()), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
                                 nullptr, &count), "图标转换失败", ioError);
    std::string result(count, 0);
    require(CryptBinaryToStringA(bytes.data(), DWORD(bytes.size()), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
                                 result.data(), &count), "图标转换失败", ioError);
    result.resize(count);
    if (!result.empty() && result.back() == '\0') result.pop_back();
    return result;
}
std::vector<unsigned char> readSmall(const Path& path, size_t maximum) {
    File file(path);
    require(file.length() && file.length() <= maximum, "资源为空或超过大小限制");
    std::vector<unsigned char> bytes(file.length());
    file.read(bytes.data(), bytes.size());
    return bytes;
}
void openPath(const Path& path) {
    require(INT_PTR(ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, path.parent_path().c_str(), SW_SHOW)) > 32,
            "打开失败: " + utf8(path), ioError);
}
std::string shortLabel(std::string s, size_t limit) {
    auto w = wide(s);
    if (w.size() <= limit) return s;
    w.resize(limit);
    if (IS_HIGH_SURROGATE(w.back())) w.pop_back();
    return utf8(w + L"…");
}
class Studio {
    ui::Application application;
    ui::Window window{ui::WindowOptions{"SQInstallerCreator", {984, 660}, false}};
    ui::Button fresh{window, "新建"}, open{window, "打开项目"}, saveAs{window, "保存项目"};
    ui::Button chooseExe{window, "选择主程序"}, chooseFolder{window, "选择目录"}, chooseOut{window, "另存为"};
    ui::TextBox exe{window}, folder{window}, name{window}, version{window}, publisher{window}, id{window};
    ui::TextBox website{window}, level{window}, output{window};
    ui::TextBox subfolder{window};
    ui::TextBox license{window, ui::WidgetOptions{.multiline = true}};
    ui::TextBox agreement{window, ui::WidgetOptions{.multiline = true}};
    ui::CheckBox privacy{window, "作为隐私政策"};
    std::string agreementTitle() const { return privacy.checked() ? "隐私政策" : "用户协议"; }
    ui::Button chooseIcon{window, "选择图片"}, clearIcon{window, "恢复默认"};
    ui::Button chooseLicense{window, "导入文本"}, chooseAgreement{window, "导入文本"};
    ui::Button clearLicense{window, "清空"}, clearAgreement{window, "清空"};
    ui::CheckBox start{window, "开始菜单"}, desktop{window, "桌面快捷方式"}, custom{window, "可改路径"};
    ui::CheckBox registration{window, "注册卸载信息"}, launch{window, "安装后启动"};
    ui::Label status{window, "选择主程序，或拖入 EXE 文件"};
    ui::ProgressBar progress{window};
    ui::Button buildButton{window, "生成安装包"}, run{window, "打开安装器"}, reveal{window, "输出目录"};
    ui::Button toggle{window, "打包文件"}, advanced{window, "高级选项"};
    FileView fileView{window};
    IconView previewIcon{window, 649, 189};
    bool scanning = false;
    bool advancedExpanded = false;
    Task task;
    Path lastOutput, projectFile;
    std::string iconBytes;
    std::vector<ui::Widget*> basic{&chooseExe,&chooseFolder,&chooseOut,&exe,&folder,&name,&version,
        &publisher,&id,&website,&level,&output,&start,&desktop,&registration,&launch};
    std::vector<ui::Widget*> details{&subfolder,&license,&agreement,&chooseIcon,&clearIcon,&chooseLicense,
        &chooseAgreement,&clearLicense,&clearAgreement,&custom,&privacy};
    std::vector<ui::Widget*> toolbar{&fresh,&open,&saveAs,&toggle,&advanced};

    void showDetails(bool value) {
        advancedExpanded = value;
        advanced.text(value ? "应用信息" : "高级选项");
        for (auto field : basic) field->visible(!value);
        for (auto field : details) field->visible(value);
        window.redraw();
    }

    void layout() {
        fresh.position(661, 23).size(80, 36);
        open.position(751, 23).size(98, 36);
        saveAs.position(859, 23).size(99, 36);
        exe.position(26, 127).size(424, 32);
        chooseExe.position(460, 126).size(114, 34);
        folder.position(26, 196).size(424, 32);
        chooseFolder.position(460, 195).size(114, 34);
        name.position(26, 265).size(335, 32);
        version.position(379, 265).size(195, 32);
        publisher.position(26, 334).size(213, 32);
        id.position(255, 334).size(319, 32);
        website.position(26, 403).size(366, 32);
        level.position(408, 403).size(166, 32);
        output.position(26, 472).size(424, 32);
        chooseOut.position(460, 471).size(114, 34);
        subfolder.position(26, 127).size(414, 32);
        SendMessageW(static_cast<HWND>(ui::native::handle(subfolder)), EM_SETCUEBANNER, TRUE,
                     reinterpret_cast<LPARAM>(L"留空使用应用名称"));
        custom.position(455, 129).size(119, 26);
        chooseIcon.position(357, 174).size(105, 32);
        clearIcon.position(471, 174).size(103, 32);
        for (auto editor : {&license, &agreement}) {
            SendMessageW(static_cast<HWND>(ui::native::handle(*editor)), EM_SETLIMITTEXT, 4 * 1024 * 1024, 0);
        }
        license.position(26, 262).size(548, 130);
        chooseLicense.position(396, 222).size(98, 32);
        clearLicense.position(502, 222).size(72, 32);
        agreement.position(26, 447).size(548, 130);
        privacy.position(216, 411).size(168, 24);
        chooseAgreement.position(396, 407).size(98, 32);
        clearAgreement.position(502, 407).size(72, 32);
        start.position(26, 533).size(110, 26);
        desktop.position(145, 533).size(133, 26);
        registration.position(285, 533).size(147, 26);
        launch.position(445, 533).size(129, 26);
        progress.position(26, 601).size(932, 5).value(0);
        status.position(26, 621).size(482, 25);
        reveal.position(514, 614).size(110, 35);
        run.position(634, 614).size(127, 35);
        buildButton.position(772, 614).size(186, 35);
        toggle.position(845, 91).size(113, 32);
        advanced.position(531, 23).size(116, 36);
        for (auto button : {&fresh,&open,&saveAs,&chooseExe,&chooseFolder,&chooseOut,&reveal,&run,&buildButton,
                            &toggle,&advanced,&chooseIcon,&clearIcon,&chooseLicense,&clearLicense,&chooseAgreement,&clearAgreement})
            style(*button, button == &buildButton);
        run.enabled(false);
        reveal.enabled(false);
    }
    void paintBasic(ui::Canvas& c) {
        text(c, 26, 98, 350, "主程序");
        text(c, 26, 167, 350, "打包目录");
        text(c, 26, 236, 290, "应用名称");
        text(c, 379, 236, 195, "版本");
        text(c, 26, 305, 213, "发布者");
        text(c, 255, 305, 318, "应用 ID");
        text(c, 26, 374, 310, "官方网站（可选）");
        text(c, 408, 374, 166, "Zstd 等级  1 - 19");
        text(c, 26, 443, 300, "安装包输出位置");
    }
    void paint(ui::Canvas& c) {
        c.fill_rect({{0, 0}, {984, 660}}, ui::colors::white);
        text(c, 26, 20, 250, "SQInstallerCreator", 24, ink, true);
        text(c, 282, 30, 240, advancedExpanded ? "图标、安装路径与条款" : "安装包创建器   /   Windows x64", 14, gray);
        c.draw_line({26, 80}, {958, 80}, line);
        if (advancedExpanded) {
            text(c, 26, 98, 540, "默认安装子目录   ·   %LOCALAPPDATA%\\Programs\\");
            text(c, 26, 181, 325, "安装包图标   ·   PNG / JPG / BMP");
            text(c, 26, 228, 360, "软件许可证（可选）", 15, ink, true);
            text(c, 26, 413, 184, agreementTitle() + "（可选）", 15, ink, true);
        } else paintBasic(c);
        c.draw_line({602, 104}, {602, 578}, line);
        if (fileView.visible()) {
            text(c, 631, 98, 204, "打包文件", 15, ink, true);
            text(c, 631, 136, 325, "排除规则（如 *.pdb;*.ilk;缓存）", 13, gray);
            return;
        }
        text(c, 631, 98, 204, "安装窗口预览", 15, ink, true);
        c.fill_rounded_rect({{631, 132}, {327, 462}}, 9, {251, 249, 251});
        c.draw_rounded_rect({{631, 132}, {327, 462}}, 9, line);
        auto title = name.text().empty() ? "应用名称" : name.text();
        text(c, 649, 149, 290, shortLabel(title, 14) + " Setup", 13, gray);
        if (iconBytes.empty()) brand(c, 649, 189);
        text(c, 724, 188, 221, shortLabel(title, 10), 18, ink, true);
        text(c, 724, 220, 218, shortLabel(version.text(), 14) + "   ·   x64", 13, gray);
        text(c, 649, 264, 288, shortLabel(publisher.text(), 19), 13, gray);
        c.draw_line({649, 299}, {939, 299}, line);
        text(c, 649, 314, 286, "安装位置", 13);
        text(c, 649, 341, 285, "…\\Programs\\" + shortLabel(subfolder.text().empty() ? title : subfolder.text(), 12), 13, gray);
        text(c, 649, 370, 285, custom.checked() ? "当前用户   ·   可浏览更改路径" : "当前用户   ·   固定路径", 13, {44, 112, 86});
        bool hasLicense = GetWindowTextLengthW(static_cast<HWND>(ui::native::handle(license))) > 0;
        bool hasAgreement = GetWindowTextLengthW(static_cast<HWND>(ui::native::handle(agreement))) > 0;
        if (hasLicense) text(c, 649, 404, 286, "查看软件许可证", 13, rose);
        if (hasAgreement) text(c, 649, hasLicense ? 431 : 404, 286, "查看" + agreementTitle(), 13, rose);
        c.fill_rounded_rect({{649, 472}, {291, 43}}, 7, rose);
        c.font({"Microsoft YaHei UI", 15, true, ui::TextAlign::Center})
            .draw_text({{649, 472}, {291, 43}}, "立即安装", ui::colors::white);
        if (hasLicense || hasAgreement) text(c, 649, 526, 285, "勾选同意后可安装", 12, gray);
        text(c, 649, 570, 285, "SQInstallerCreator    /    NinaUI", 12, gray);
    }
    void populate(const Project& p) {
        previewIcon.set(p.iconData);
        showDetails(false);
        fileView.reset(p);
        toggle.text("打包文件");
        name.text(p.name);
        publisher.text(p.publisher);
        version.text(p.version);
        id.text(p.id);
        website.text(p.website);
        subfolder.text(utf8(p.installFolder));
        license.text(p.licenseText);
        agreement.text(p.agreementText);
        privacy.checked(p.agreementTitle == "隐私政策");
        iconBytes = p.iconData;
        folder.text(utf8(p.source));
        exe.text(utf8(p.source / p.entry));
        output.text(utf8(p.output));
        level.text(std::to_string(p.level));
        start.checked(p.startMenu);
        desktop.checked(p.desktop);
        custom.checked(p.allowCustom);
        registration.checked(p.registerApplication);
        launch.checked(p.launch);
        lastOutput.clear();
        run.enabled(false);
        reveal.enabled(false);
        progress.value(0);
        window.redraw();
    }
    Project collect() {
        Project p;
        p.name = name.text();
        p.publisher = publisher.text();
        p.version = version.text();
        p.website = website.text();
        p.id = id.text();
        p.source = Path(wide(folder.text())).lexically_normal();
        Path program = Path(wide(exe.text())).lexically_normal();
        p.entry = program.is_absolute() ? program.lexically_relative(p.source) : program;
        p.output = Path(wide(output.text())).lexically_normal();
        p.exclude = fileView.patterns();
        require(p.source.is_absolute() && p.output.is_absolute(), "请选择主程序、打包目录和输出路径");
        auto value = level.text();
        require(value.size() <= 2 && !value.empty() && value.find_first_not_of("0123456789") == value.npos,
                "压缩等级应为 1 至 19 的整数");
        p.level = std::stoi(value);
        require(p.level >= 1 && p.level <= 19, "压缩等级应为 1 至 19 的整数");
        p.desktop = desktop.checked();
        p.startMenu = start.checked();
        p.allowCustom = custom.checked();
        p.registerApplication = registration.checked();
        p.launch = launch.checked();
        p.installFolder = Path(wide(subfolder.text())).make_preferred();
        p.iconData = iconBytes;
        p.licenseText = license.text();
        p.agreementText = agreement.text();
        p.agreementTitle = agreementTitle();
        validateApp(p);
        return p;
    }
    void select(const Path& path) {
        if (path.empty() || task.running()) return;
        if (equal(path.extension(), L".ninainstaller")) {
            populate(load(path));
            projectFile = path;
            status.text("已打开 " + utf8(path.filename()));
            return;
        }
        require(equal(path.extension(), L".exe"), "请选择应用程序或安装项目");
        Project p;
        p.source = path.parent_path();
        p.entry = path.filename();
        p.name = utf8(path.stem());
        p.publisher = p.name;
        p.id = "SQ." + hex(hashText(p.name)).substr(0, 16);
        p.output = p.source.parent_path() / L"dist" / (path.stem().wstring() + L"-Setup.exe");
        if (equal(p.output.parent_path(), p.source))
            p.output = p.source.parent_path() / L"installers" / p.output.filename();
        populate(p);
        projectFile.clear();
        status.text("将打包所选目录下的全部文件");
    }
    void busy(bool value) {
        for (auto group : {&basic, &details, &toolbar})
            for (auto field : *group) field->enabled(!value);
        fileView.enable(!value);
        buildButton.enabled(true).text(value ? (scanning ? "取消扫描" : "取消构建") : "生成安装包");
        run.enabled(!value && !lastOutput.empty());
        reveal.enabled(!value && !lastOutput.empty());
    }
    void attempt(auto fn) {
        try { fn(); }
        catch (const std::exception& e) { ui::message(window, "SQInstallerCreator", message(e)); }
    }
    void events() {
        auto refresh = [&] { attempt([&] {
            auto p = collect();
            fileView.start(task, p);
            scanning = true;
            busy(true);
        }); };
        fileView.onRefresh(refresh);
        toggle.on_click([&, refresh] {
            fileView.show(!fileView.visible());
            previewIcon.visible(!fileView.visible());
            toggle.text(fileView.visible() ? "安装预览" : "打包文件");
            if (fileView.visible() && !exe.text().empty()) refresh();
        });
        for (auto input : {&name,&version,&publisher,&subfolder,&license,&agreement})
            input->on_change([&] { window.redraw(); });
        custom.on_change([&] { window.redraw(); });
        privacy.on_change([&] { window.redraw(); });
        fresh.on_click([&] { populate({}); projectFile.clear(); status.text("请选择主程序"); });
        open.on_click([&] { attempt([&] { select(browse(window, Pick::project, projectFile)); }); });
        chooseExe.on_click([&] { attempt([&] { select(browse(window, Pick::program, wide(exe.text()))); }); });
        chooseFolder.on_click([&] { attempt([&] {
            auto path = browse(window, Pick::folder, wide(folder.text()));
            if (!path.empty()) folder.text(utf8(path));
        }); });
        chooseOut.on_click([&] { attempt([&] {
            auto path = browse(window, Pick::output, wide(output.text()));
            if (!path.empty()) output.text(utf8(path));
        }); });
        chooseIcon.on_click([&] { attempt([&] {
            auto path = browse(window, Pick::image);
            if (path.empty()) return;
            auto bytes = readSmall(path, 4 * 1024 * 1024);
            auto encoded = base64(bytes);
            previewIcon.set(encoded);
            previewIcon.visible(!fileView.visible());
            iconBytes = std::move(encoded);
            window.redraw();
        }); });
        clearIcon.on_click([&] {
            previewIcon.set({});
            iconBytes.clear();
            window.redraw();
        });
        auto bindEditor = [&](ui::TextBox& editor, ui::Button& pick, ui::Button& clear) {
            pick.on_click([&] { attempt([&] {
                auto path = browse(window, Pick::legal);
                if (path.empty()) return;
                auto bytes = readSmall(path, 2 * 1024 * 1024);
                std::string value(bytes.begin(), bytes.end());
                if (value.starts_with("\xef\xbb\xbf")) value.erase(0, 3);
                wide(value);
                editor.text(value);
                window.redraw();
            }); });
            clear.on_click([&] { editor.text(""); window.redraw(); });
        };
        bindEditor(license, chooseLicense, clearLicense);
        bindEditor(agreement, chooseAgreement, clearAgreement);
        advanced.on_click([&] { showDetails(!advancedExpanded); });
        saveAs.on_click([&] { attempt([&] {
            auto p = collect();
            auto path = browse(window, Pick::saveProject, projectFile.empty()
                ? p.source.parent_path() / (wide(p.name) + L".ninainstaller") : projectFile);
            if (path.empty()) return;
            save(p, path);
            projectFile = path;
            status.text("已保存 " + utf8(path.filename()));
        }); });
        window.on_drop_files([&](const std::vector<std::string>& paths) {
            if (!paths.empty()) attempt([&] { select(wide(paths.front())); });
        });
        buildButton.on_click([&] { attempt([&] {
            if (task.running()) {
                task.cancel();
                buildButton.enabled(false);
                return;
            }
            auto p = collect();
            scanning = false;
            task.start([p](const Progress& fn) { build(p, fn); });
            lastOutput = p.output;
            busy(true);
        }); });
        run.on_click([&] { attempt([&] { openPath(lastOutput); }); });
        reveal.on_click([&] { attempt([&] { openPath(lastOutput.parent_path()); }); });
        ui::start_timer(70, [&] {
            try {
                if (!task.poll(progress, status)) return;
                if (scanning) {
                    fileView.finish();
                    status.text("扫描完成，已计入卸载器");
                    busy(false);
                    return;
                }
                status.text(std::format("构建完成    {:.2f} MiB    {}", fs::file_size(lastOutput) / 1048576.0,
                                        utf8(lastOutput.filename())));
                busy(false);
            } catch (const std::exception& e) {
                if (scanning) fileView.failed();
                else lastOutput.clear();
                busy(false);
                status.text(errorCode(e) == cancelled ? "操作已取消" : (scanning ? "扫描失败" : "构建失败"));
                if (errorCode(e) != cancelled) ui::message(window, status.text(), message(e));
            }
        });
    }
public:
    int show(const std::vector<std::wstring>& args) {
        layout();
        populate({});
        events();
        window.on_paint([&](ui::Canvas& canvas) { paint(canvas); });
        window.show();
        if (!args.empty()) attempt([&] { select(args.front()); });
        return application.run();
    }
};
}
}

int app(int, char**) {
    try {
        auto args = sq::arguments();
        sq::Com com;
        return sq::Studio{}.show(args);
    } catch (const std::exception& e) {
        sq::displayError(e);
        return sq::errorCode(e);
    }
}
