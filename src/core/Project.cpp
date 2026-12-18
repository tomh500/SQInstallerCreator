#include "SQ/Internal.h"
#include <set>
#include <shlwapi.h>
#pragma comment(lib, "shlwapi.lib")

namespace sq {
namespace {
void fields(const Json& j, std::initializer_list<std::string_view> names) {
    require(j.is_object(), "配置段必须是 JSON 对象");
    for (const auto& [key, value] : j.items())
        require(std::ranges::find(names, key) != names.end(), "未知或当前版本不支持的配置: " + key);
}
struct OrdinalLess {
    bool operator()(const Path& a, const Path& b) const {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    }
};
void validateFiles(const Manifest& m) {
    require(!m.files.empty() && m.files.size() <= maxFiles, "文件数量超出范围");
    std::set<Path, OrdinalLess> files;
    for (const auto& [path, size] : m.files) {
        relativePath(path);
        require(files.insert(path).second, "重复文件: " + utf8(path));
        require(!equal(*path.begin(), receipt), "清单文件名被占用");
        if (equal(*path.begin(), remover))
            require(path == remover && size > 0, "保留名称 Uninstall.exe");
    }
    for (const auto& [path, size] : m.files) {
        for (auto parent = path.parent_path(); !parent.empty(); parent = parent.parent_path())
            require(!files.contains(parent), "文件与目录重名: " + utf8(parent));
    }
    require(files.contains(m.app.entry) && files.contains(remover), "找不到入口 EXE 或卸载器");
}
}
void validateApp(const Project& p) {
    for (auto text : {&p.id, &p.name, &p.version, &p.publisher}) {
        auto w = wide(*text);
        require(!w.empty() && w.size() <= 120 && w.find_first_of(L"\r\n\t") == w.npos,
                "应用 ID、名称、版本和发布者均须为 1 至 120 个字符");
    }
    require(p.id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") ==
            std::string::npos && p.id != "." && p.id != "..", "应用 ID 仅允许英文字母、数字、点、横线和下划线");
    Path name = wide(p.name);
    relativePath(name);
    require(name == name.filename(), "应用名称不能包含路径");
    if (!p.installFolder.empty()) relativePath(p.installFolder);
    require(p.agreementTitle == "用户协议" || p.agreementTitle == "隐私政策",
            "legal.agreementTitle 仅支持用户协议或隐私政策");
    require(p.licenseText.size() <= 2 * 1024 * 1024 && p.agreementText.size() <= 2 * 1024 * 1024,
            "每份条款不得超过 2 MiB");
    for (auto& doc : {&p.licenseText, &p.agreementText}) {
        wide(*doc);
        require(doc->empty() || doc->find_first_not_of(" \t\r\n") != doc->npos, "条款不能只包含空白字符");
    }
    require(p.iconData.size() <= 6 * 1024 * 1024 && !p.iconData.contains('\0'), "应用图标数据不合法");
    relativePath(p.entry);
    require(equal(p.entry.extension(), L".exe") && !equal(*p.entry.begin(), remover), "主程序必须是相对 EXE 路径");
    require(p.website.empty() || ((p.website.starts_with("https://") || p.website.starts_with("http://")) &&
            wide(p.website).size() < 2048), "网站地址无效");
}
Path defaultDirectory(const Project& p) {
    return known(FOLDERID_LocalAppData) / L"Programs" / (p.installFolder.empty() ? Path(wide(p.name)) : p.installFolder);
}
Json metadata(const Project& p) {
    Json j = {{"schemaVersion", 1},
            {"application", {{"id", p.id}, {"name", p.name}, {"version", p.version},
                {"publisher", p.publisher}, {"architecture", "x64"}, {"website", p.website},
                {"entryPoint", utf8(p.entry)}}},
            {"installation", {{"scope", "currentUser"}, {"allowCustomDirectory", p.allowCustom},
                {"registerApplication", p.registerApplication}, {"launchAfterInstall", p.launch}}},
            {"shortcuts", {{"desktop", p.desktop}, {"startMenu", p.startMenu}}},
            {"branding", {{"iconData", p.iconData}}},
            {"legal", {{"licenseText", p.licenseText}, {"agreementText", p.agreementText}}}};
    if (p.agreementTitle != "用户协议") j["legal"]["agreementTitle"] = p.agreementTitle;
    if (!p.installFolder.empty()) j["installation"]["directory"] = "%LOCALAPPDATA%\\Programs\\" + utf8(p.installFolder);
    return j;
}
Project parseMetadata(const Json& j) {
    require(j.at("schemaVersion").is_number_unsigned() && j.at("schemaVersion") == 1, "仅支持 schemaVersion 1");
    const auto& a = j.at("application");
    fields(a, {"name","id","version","publisher","entryPoint","architecture","website"});
    Project p;
    p.id = a.at("id");
    p.name = a.at("name");
    p.version = a.at("version");
    p.publisher = a.at("publisher");
    p.entry = Path(wide(a.at("entryPoint"))).make_preferred();
    p.website = a.value("website", "");
    require(a.value("architecture", "x64") == "x64", "目前只支持 x64");
    const auto inst = j.value("installation", Json::object());
    fields(inst, {"scope","allowCustomDirectory","allowAllUsers","createUninstaller","registerApplication",
                  "directory","launchAfterInstall"});
    require(inst.value("scope", "currentUser") == "currentUser" && !inst.value("allowAllUsers", false) &&
            inst.value("createUninstaller", true), "目前仅支持当前用户安装，必须创建卸载器");
    if (inst.contains("directory")) {
        constexpr std::string_view prefix = "%LOCALAPPDATA%\\Programs\\";
        auto dir = inst.at("directory").get<std::string>();
        require(dir.starts_with(prefix) && dir.size() > prefix.size(), "默认目录须在 %LOCALAPPDATA%\\Programs 下");
        p.installFolder = Path(wide(dir.substr(prefix.size()))).make_preferred();
    }
    p.allowCustom = inst.value("allowCustomDirectory", true);
    p.registerApplication = inst.value("registerApplication", true);
    p.launch = inst.value("launchAfterInstall", false);
    auto shortcuts = j.value("shortcuts", Json::object());
    fields(shortcuts, {"desktop", "startMenu"});
    p.desktop = shortcuts.value("desktop", false);
    p.startMenu = shortcuts.value("startMenu", true);
    auto branding = j.value("branding", Json::object());
    fields(branding, {"iconData"});
    p.iconData = branding.value("iconData", "");
    auto legal = j.value("legal", Json::object());
    fields(legal, {"licenseText", "agreementText", "agreementTitle"});
    p.agreementTitle = legal.value("agreementTitle", p.agreementTitle);
    p.licenseText = legal.value("licenseText", "");
    p.agreementText = legal.value("agreementText", "");
    validateApp(p);
    return p;
}
Project load(const Path& file) {
    try {
        auto j = Json::parse(readText(file));
        fields(j, {"schemaVersion","application","installation","shortcuts","branding","legal","package"});
        auto p = parseMetadata(j);
        auto& pack = j.at("package");
        fields(pack, {"source","output","compression","compressionLevel","exclude"});
        require(pack.value("compression", "zstd") == "zstd", "压缩算法仅支持 zstd");
        auto level = pack.value("compressionLevel", Json(9));
        require(level.is_number_integer() && level >= 1 && level <= 19, "压缩等级应为整数 1 至 19");
        p.level = level.get<int>();
        p.exclude = pack.value("exclude", std::vector<std::string>{});
        auto base = fs::absolute(file).parent_path();
        auto resolve = [&](const char* key) {
            Path path = wide(pack.at(key));
            require(!path.empty(), std::string("空路径: package.") + key);
            auto result = (base / path).lexically_normal();
            return result.has_filename() ? result : result.parent_path();
        };
        p.source = resolve("source");
        p.output = resolve("output");
        return p;
    } catch (const Json::exception& e) {
        throw Error(invalid, std::string("项目格式错误: ") + e.what());
    }
}
void save(const Project& p, const Path& file) {
    validateApp(p);
    require(equal(file.extension(), L".ninainstaller"), "项目扩展名应为 .ninainstaller");
    auto j = metadata(p);
    j["package"] = {{"source", utf8(p.source)}, {"output", utf8(p.output)},
                    {"compression", "zstd"}, {"compressionLevel", p.level}, {"exclude", p.exclude}};
    auto temp = uniquePath(file.parent_path());
    try {
        auto data = j.dump(2);
        require(data.size() <= maxJson, "项目文件超过 16 MiB");
        writeText(temp, data);
        publish(temp, file, true);
    } catch (...) { DeleteFileW(temp.c_str()); throw; }
}
Json encode(const Manifest& m) {
    auto j = metadata(m.app);
    for (auto& [path, size] : m.files) j["files"].push_back({{"path", utf8(path)}, {"size", size}});
    return j;
}
Manifest decode(const Json& json) {
    Manifest m;
    m.app = parseMetadata(json);
    auto& files = json.at("files");
    require(files.is_array() && files.size() <= maxFiles, "文件数量超限", corrupt);
    for (auto& item : files) {
        auto& size = item.at("size");
        require(size.is_number_unsigned() && size.get<Size>() <= maxData - m.total, "解压数据超限", corrupt);
        m.files.push_back({Path(wide(item.at("path"))).make_preferred(), size.get<Size>()});
        m.total += size.get<Size>();
    }
    validateFiles(m);
    return m;
}
Manifest validate(const Project& p, const Progress& fn) {
    validateApp(p);
    makeIcon(p.iconData, 62);
    require(p.level >= 1 && p.level <= 19, "压缩等级必须在 1 至 19 之间");
    require(p.source.has_filename() && equal(p.output.extension(), L".exe"), "请选择源目录及输出 EXE");
    auto sourceLock = pin(p.source);
    for (auto path = p.output; path.has_filename(); path = path.parent_path())
        require(!equal(path, p.source), "输出文件不能位于源目录内");
    require(!equal(p.output.parent_path(), module().parent_path()), "输出请使用独立目录，避免覆盖工具");
    Manifest m;
    m.app = p;
    auto add = [&](Path relative, const Path& path) {
        auto size = fs::file_size(path);
        require(size <= maxData - m.total && m.files.size() < maxFiles, "超过 32 GiB 或 50000 文件上限");
        m.total += size;
        m.files.push_back({relative, size});
    };
    std::vector<Path> patterns;
    require(p.exclude.size() <= 256, "排除规则最多 256 条");
    for (auto& pattern : p.exclude) {
        require(!pattern.empty() && pattern.size() <= 1024 && !pattern.contains(';'), "排除规则无效");
        patterns.push_back(Path(wide(pattern)).make_preferred());
    }
    for (fs::recursive_directory_iterator it(p.source), end; it != end; ++it) {
        const auto& item = *it;
        auto path = item.path();
        report(fn, 0, 0, "扫描 " + utf8(path.filename()));
        checkPlain(path, item.is_directory());
        auto rel = path.lexically_relative(p.source);
        relativePath(rel);
        bool excluded = std::ranges::any_of(patterns, [&](const Path& pattern) {
            auto target = pattern.has_parent_path() ? rel : rel.filename();
            return PathMatchSpecExW(target.c_str(), pattern.c_str(), PMSF_NORMAL) == S_OK;
        });
        if (excluded) {
            it.disable_recursion_pending();
            continue;
        }
        require(!equal(*rel.begin(), remover) && !equal(*rel.begin(), receipt), "源目录包含安装器保留名称");
        if (!item.is_directory()) add(rel, path);
    }
    add(remover, module().parent_path() / L"SQUninstaller.exe");
    validateFiles(m);
    File exe(p.source / p.entry);
    IMAGE_DOS_HEADER dos{};
    exe.read(&dos, sizeof dos);
    require(dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew > 0, "入口不是有效的 PE 文件");
    exe.seek(dos.e_lfanew);
    IMAGE_NT_HEADERS64 nt{};
    exe.read(&nt, sizeof nt);
    require(nt.Signature == IMAGE_NT_SIGNATURE && nt.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64 &&
            nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
            !(nt.FileHeader.Characteristics & IMAGE_FILE_DLL), "主程序必须是 x64 应用程序");
    return m;
}
}
