#include "SQ/Internal.h"
#include <set>

namespace sq {
namespace {
struct Record {
    Path root = module().parent_path();
    Guards locks = pin(root);
    Json json;
    Manifest manifest;
    Record() {
        require(equal(module().filename(), remover), "请运行已安装目录中的 Uninstall.exe");
        checkTarget(root);
        auto text = readText(root / receipt);
        json = Json::parse(text);
        manifest = decode(json);
        checkRegistration(manifest.app, root, hex(hashText(text)));
    }
};
bool present(const Path& path) {
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    auto error = GetLastError();
    require(error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND, "无法检查文件: " + utf8(path), ioError);
    return false;
}
// Windows 不允许直接删除正在映射的 EXE。先在同一卷改名移出应用目录。
// 清理进程只接收内部 GUID 文件名。工作目录单独传给 Win32，用户路径不进入命令。
Path retire(const Path& root) {
    auto temp = fs::temp_directory_path();
    if (!temp.has_filename()) temp = temp.parent_path();
    auto parent = equal(root.root_name(), temp.root_name()) ? temp : root.parent_path();
    auto lock = pin(parent);
    auto retired = Path(uniquePath(parent).wstring() + L".tmp");
    publish(module(), retired, false);
    return retired;
}
void scheduleCleanup(const Path& retired) {
    auto cmd = known(FOLDERID_System) / L"cmd.exe";
    auto name = retired.filename().wstring();
    // 通过匿名管道的 EOF 等待父进程退出。/D 禁用 AutoRun，无外部脚本或轮询延时。
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE reader{}, writer{};
    checkWin(CreatePipe(&reader, &writer, &security, 0), retired);
    Handle input(reader), signal(writer);
    checkWin(SetHandleInformation(writer, HANDLE_FLAG_INHERIT, 0), retired);
    auto command = L"cmd.exe /D /Q /V:OFF /C set /p sqwait= & del /q " + name;
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = reader;
    PROCESS_INFORMATION process{};
    checkWin(CreateProcessW(cmd.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                            retired.parent_path().c_str(), &startup, &process), cmd);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    // 退出时由内核关闭写端；此时映像已不再被当前进程使用。
    (void)signal.release();
}
}
Manifest installed() { return Record{}.manifest; }
void uninstall(const Progress& fn) {
    auto operation = lockApplication(installed().app);
    Record record;
    auto& [root, locks, json, m] = record;
    std::vector<Path> remove;
    std::set<Path> directories;
    Size done = 0;
    // 先检查全部路径，再修改文件。注册表绑定清单摘要，修改过的数据默认保留。
    for (size_t i = 0; i < m.files.size(); ++i) {
        const auto& entry = m.files[i];
        auto path = root / entry.relative;
        report(fn, done, m.total, "检查 " + utf8(entry.relative));
        done += entry.size;
        if (!present(path)) continue;
        auto parent = pin(path.parent_path());
        checkPlain(path, false);
        if (entry.relative == remover || json["files"][i].value("preserved", false)) continue;
        if (fs::file_size(path) == entry.size && hashFile(path) == json["files"][i].at("sha256").get<std::string>())
            remove.push_back(path);
        for (auto dir = path.parent_path(); dir != root; dir = dir.parent_path()) directories.insert(dir);
    }
    for (bool desktop : {true, false}) {
        auto key = desktop ? "desktop" : "startMenu";
        if (!json.at("links").contains(key)) continue;
        auto path = shortcut(m.app, desktop);
        auto parent = pin(path.parent_path());
        if (present(path) && hashFile(path) == json.at("links").at(key).get<std::string>()) remove.push_back(path);
    }
    report(fn, m.total, m.total, "移除安装文件");
    for (auto& path : remove) {
        auto parent = pin(path.parent_path());
        checkPlain(path, false);
        checkWin(DeleteFileW(path.c_str()), path);
    }
    for (auto& dir : directories | std::views::reverse) {
        auto parent = pin(dir.parent_path());
        checkPlain(dir, true);
        RemoveDirectoryW(dir.c_str());
    }
    auto retired = retire(root);
    try {
        scheduleCleanup(retired);
        unregisterInstall(m.app);
    } catch (...) {
        publish(retired, root / remover, false);
        throw;
    }
    checkWin(DeleteFileW((root / receipt).c_str()), root / receipt);
    locks.clear();
    RemoveDirectoryW(root.c_str());
}
}
