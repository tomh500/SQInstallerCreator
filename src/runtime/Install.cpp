#include "SQ/Internal.h"

namespace sq {
namespace {
// 回滚只尝试清单内的路径，绝不递归遍历目标目录，遇到被替换的父目录时停止该项。
void cleanup(const Manifest& m, const Path& root, const std::vector<Path>& links) noexcept {
    for (auto& link : links) {
        try {
            auto lock = pin(link.parent_path());
            DeleteFileW(link.c_str());
        } catch (...) {}
    }
    try {
        auto lock = pin(root);
        DeleteFileW((root / receipt).c_str());
        for (auto& item : m.files) {
            try {
                Path path = root / item.relative;
                auto parents = pin(path.parent_path());
                DeleteFileW(path.c_str());
                parents.clear();
                for (auto dir = path.parent_path(); dir != root; dir = dir.parent_path())
                    RemoveDirectoryW(dir.c_str());
            } catch (...) {}
        }
        lock.clear();
        RemoveDirectoryW(root.c_str());
    } catch (...) {}
}
}
void install(const Options& options, const Progress& fn) {
    Com com;
    Package pkg(module());
    auto& m = pkg.manifest;
    auto& app = m.app;
    require(options.acceptedTerms || (app.licenseText.empty() && app.agreementText.empty()),
            "须接受随包条款，静默安装需明确指定 --accept-terms");
    auto operation = lockApplication(app);
    auto previous = findInstall(app);
    Path root = options.directory.empty() ? (previous ? previous->root : defaultDirectory(app)) : options.directory;
    checkTarget(root);
    if (previous) {
        require(previous->comparison >= 0, "已安装更高版本 " + previous->manifest.app.version + "，禁止降级", conflict);
        require(equal(root, previous->root), "升级或修复须使用原安装目录", conflict);
    } else require(app.allowCustom || equal(root, defaultDirectory(app)), "此项目禁止更改安装路径");
    std::unique_ptr<File> log;
    if (!options.log.empty()) {
        checkTarget(options.log);
        auto lock = pin(options.log.parent_path());
        log = std::make_unique<File>(options.log, true);
    }
    auto note = [&](std::string s) {
        if (!log) return;
        s += "\r\n";
        log->write(s.data(), s.size());
    };
    note("验证 " + app.id + " " + app.version + " " + utf8(root));
    pkg.verify(fn);
    auto parents = pin(root.parent_path(), true);
    if (!previous)
        require(GetFileAttributesW(root.c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND,
                "目标已存在，请选择新的独立目录", conflict);
    ULARGE_INTEGER free{};
    checkWin(GetDiskFreeSpaceExW(root.parent_path().c_str(), &free, nullptr, nullptr), root);
    require(free.QuadPart >= m.total + maxJson + 4096 * m.files.size(), "磁盘空间不足", ioError);
    std::vector<Path> links;
    links.reserve(2);
    auto stage = uniquePath(root.parent_path());
    checkWin(CreateDirectoryW(stage.c_str(), nullptr), stage);
    bool moved = false;
    try {
        auto guard = pin(stage);
        Json record = pkg.extract(stage, fn);
        report(fn, m.total, m.total, "注册当前用户应用");
        note("解压完成 " + std::to_string(m.total) + " bytes");
        if (previous) {
            note("原版本 " + previous->manifest.app.version + "，准备更新 " + utf8(stage));
            updateInstall(*previous, m, stage, record, options, fn);
            guard.clear();
            cleanup(m, stage, {});
            return;
        }
        guard.clear();
        publish(stage, root, false);
        moved = true;
        guard = pin(root);
        record["links"] = Json::object();
        for (bool desktop : {false, true}) {
            if (!(desktop ? options.desktop : options.startMenu)) continue;
            auto link = shortcut(app, desktop);
            createLink(app, root, link);
            links.push_back(std::move(link));
            record["links"][desktop ? "desktop" : "startMenu"] = hashFile(links.back());
        }
        auto text = record.dump();
        require(text.size() <= maxJson, "安装记录过大");
        writeText(root / receipt, text);
        note("写入安装记录 " + utf8(root / receipt));
        registerInstall(m, root, hex(hashText(text)));
    } catch (const std::exception& e) {
        cleanup(m, moved ? root : stage, links);
        note("回滚 " + message(e));
        throw;
    }
}
}
