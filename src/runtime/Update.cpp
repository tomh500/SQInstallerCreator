#include "SQ/Internal.h"
#include <map>
#include <set>

namespace sq {
namespace {
struct Less {
    bool operator()(const Path& a, const Path& b) const {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    }
};
bool existsFile(const Path& file) {
    if (GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES) {
        auto error = GetLastError();
        require(error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND,
                "无法检查文件 " + utf8(file), ioError);
        return false;
    }
    auto locks = pin(file.parent_path());
    checkPlain(file, false);
    return true;
}
void checkAvailable(const Path& file) {
    auto locks = pin(file.parent_path());
    checkPlain(file, false);
    auto h = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr, OPEN_EXISTING,
                         FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    require(h != INVALID_HANDLE_VALUE, "文件被占用或不可写，请关闭相关程序后重试。\n" + utf8(file), conflict);
    Handle guard(h);
}
bool programFile(const Path& path) {
    auto ext = path.extension();
    return equal(ext, L".exe") || equal(ext, L".dll") || equal(ext, L".pyd") || equal(ext, L".ocx");
}

// source 为空表示移除旧文件，backup 为空表示仅新增。备份与目标在同一卷。
struct Change {
    Path target, source, backup;
    bool saved = false, placed = false;
};
struct Changes {
    std::vector<Change> files;
    std::vector<Path> temporaryLinks;
    std::set<Path> created;
    Path directory, journal;

    explicit Changes(const Path& root)
        : directory(uniquePath(root.parent_path())), journal(directory / "changes.json") {
        checkWin(CreateDirectoryW(directory.c_str(), nullptr), directory);
    }
    void plan(const Path& target, const Path& source, bool replace, bool link = false) {
        if (replace) checkAvailable(target);
        else require(!existsFile(target), "目标文件不属于旧版，已保留 " + utf8(target), conflict);
        auto backup = replace ? uniquePath(link ? target.parent_path() : directory) : Path{};
        files.push_back({target, source, backup});
    }
    void apply(const Progress& fn) {
        Json moves = Json::array();
        for (const auto& item : files)
            moves.push_back({{"target", utf8(item.target)}, {"backup", utf8(item.backup)}, {"source", utf8(item.source)}});
        writeText(journal, moves.dump());
        Size done = 0;
        for (auto& item : files) {
            report(fn, done++, files.size(), "正在替换 " + utf8(item.target.filename()));
            auto parent = item.target.parent_path();
            for (auto dir = parent; dir.has_filename() && !fs::exists(dir); dir = dir.parent_path())
                created.insert(dir);
            auto locks = pin(parent, true);
            if (!item.backup.empty()) {
                checkAvailable(item.target);
                publish(item.target, item.backup, false);
                item.saved = true;
            }
            if (!item.source.empty()) {
                auto sourceLocks = pin(item.source.parent_path());
                checkPlain(item.source, false);
                publish(item.source, item.target, false);
                item.placed = true;
            }
        }
    }
    // 只撤销成功执行过的操作。遇到新的同名文件或文件锁时留下备份和日志。
    bool restore() noexcept {
        bool restored = true;
        for (auto& item : files | std::views::reverse) {
            if (!item.saved && !item.placed) continue;
            try {
                auto locks = pin(item.target.parent_path());
                if (item.placed) {
                    auto sourceLocks = pin(item.source.parent_path());
                    checkPlain(item.target, false);
                    publish(item.target, item.source, false);
                }
                if (item.saved) publish(item.backup, item.target, false);
            } catch (...) { restored = false; }
        }
        for (const auto& dir : created | std::views::reverse) {
            try {
                auto locks = pin(dir.parent_path());
                checkPlain(dir, true);
                RemoveDirectoryW(dir.c_str());
            } catch (...) {}
        }
        return restored;
    }
    void finish(bool committed) noexcept {
        bool clean = true;
        auto discard = [&](const Path& path) {
            try {
                auto locks = pin(path.parent_path());
                if (existsFile(path) && !DeleteFileW(path.c_str())) clean = false;
            } catch (...) { clean = false; }
        };
        if (committed)
            for (const auto& item : files) if (item.saved) discard(item.backup);
        for (const auto& path : temporaryLinks) discard(path);
        if (clean) discard(journal);
    }
};

void planFiles(Changes& changes, const PreviousInstall& old, const Manifest& next,
               const Path& stage, Json& record, const Progress& fn) {
    std::map<Path, size_t, Less> incoming;
    for (size_t i = 0; i < next.files.size(); ++i) incoming.emplace(next.files[i].relative, i);
    Size checked = 0;
    for (size_t i = 0; i < old.manifest.files.size(); ++i) {
        auto& [relative, size] = old.manifest.files[i];
        auto target = old.root / relative;
        report(fn, checked, old.manifest.total, "检查 " + utf8(relative));
        checked += size;
        if (!existsFile(target)) continue;
        auto locks = pin(target.parent_path());
        auto match = incoming.find(relative);
        const auto& prior = old.record.at("files").at(i);
        const bool binary = programFile(relative);
        if (binary) checkAvailable(target);
        bool modified = prior.value("preserved", false) || fs::file_size(target) != size ||
                        hashFile(target) != prior.at("sha256").get<std::string>();
        if (match == incoming.end()) {
            if (!modified) changes.plan(target, {}, true);
            continue;
        }
        auto index = match->second;
        incoming.erase(match);
        auto& entry = record.at("files").at(index);
        if (modified && !binary) {
            // 配置及其他用户改动不覆盖，卸载器也不取得这些文件的删除权。
            entry["preserved"] = true;
            continue;
        }
        if (!modified && prior.at("sha256") == entry.at("sha256")) continue;
        changes.plan(target, stage / next.files[index].relative, true);
    }
    for (const auto& [relative, index] : incoming)
        changes.plan(old.root / relative, stage / relative, false);
}

void planLinks(Changes& changes, const PreviousInstall& old, const Project& app,
               const Options& options, Json& record) {
    record["links"] = Json::object();
    const auto& links = old.record.at("links");
    for (bool desktop : {false, true}) {
        auto key = desktop ? "desktop" : "startMenu";
        bool wanted = desktop ? options.desktop : options.startMenu;
        if (!wanted && !links.contains(key)) continue;
        auto before = shortcut(old.manifest.app, desktop);
        auto target = shortcut(app, desktop);
        auto locks = pin(target.parent_path());
        bool owned = links.contains(key) && existsFile(before) && hashFile(before) == links.at(key).get<std::string>();
        if (owned && (!wanted || !equal(before, target))) changes.plan(before, {}, true, true);
        if (!wanted) continue;
        if (links.contains(key) && !owned && equal(before, target) && existsFile(target)) continue;
        Path temp = uniquePath(target.parent_path()).wstring() + L".lnk";
        changes.plan(target, temp, owned && equal(before, target), true);
        createLink(app, old.root, temp);
        changes.temporaryLinks.push_back(temp);
        record["links"][key] = hashFile(temp);
    }
}
}

void updateInstall(const PreviousInstall& old, const Manifest& next, const Path& stage,
                   Json& record, const Options& options, const Progress& fn) {
    auto rootLock = pin(old.root);
    auto entry = old.root / old.manifest.app.entry;
    if (existsFile(entry)) checkAvailable(entry);
    Changes changes(old.root);
    auto backupLock = pin(changes.directory);
    try {
        planFiles(changes, old, next, stage, record, fn);
        planLinks(changes, old, next.app, options, record);
        auto text = record.dump();
        require(text.size() <= maxJson, "安装记录过大");
        writeText(stage / receipt, text);
        auto current = old.root / receipt;
        require(hashFile(current) == old.digest, "原安装记录已改变", conflict);
        changes.plan(current, stage / receipt, true);
        changes.apply(fn);
        report(fn, next.total, next.total, "提交安装记录");
        registerInstall(next, old.root, hex(hashText(text)), &old);
    } catch (...) {
        if (!changes.restore())
            throw Error(ioError, "文件被占用，未能完全恢复。请保留备份和日志 " + utf8(changes.directory));
        changes.finish(false);
        backupLock.clear();
        RemoveDirectoryW(changes.directory.c_str());
        throw;
    }
    changes.finish(true);
    backupLock.clear();
    RemoveDirectoryW(changes.directory.c_str());
}
}
