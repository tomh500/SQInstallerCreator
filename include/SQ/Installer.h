#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace sq {
namespace fs = std::filesystem;
using Path = fs::path;
using Size = std::uint64_t;

enum ExitCode { ok = 0, invalid = 2, corrupt = 3, ioError = 4, conflict = 5, cancelled = 6 };
struct Error : std::runtime_error {
    ExitCode code;
    Error(ExitCode c, const std::string& message) : std::runtime_error(message), code(c) {}
};
struct Project {
    std::string id, name, version = "1.0.0", publisher, website;
    Path entry, source, output, installFolder;
    std::vector<std::string> exclude;
    std::string iconData, licenseText, agreementText;
    int level = 9;
    bool desktop = false, startMenu = true, allowCustom = true, launch = false;
    bool registerApplication = true;
    std::string agreementTitle = "用户协议";
};
struct Entry {
    Path relative;
    Size size;
};
struct Manifest {
    Project app;
    std::vector<Entry> files;
    Size total = 0;
};
// 回调在任务线程执行，返回 false 表示请求取消。进度单位为未压缩字节。
using Progress = std::function<bool(Size, Size, const std::string&)>;
struct Options {
    Path directory;
    Path log;
    bool desktop = false, startMenu = true;
    bool acceptedTerms = false;
};
Project load(const Path& file);
void save(const Project& project, const Path& file);
Manifest validate(const Project& project, const Progress& progress = {});
void build(const Project& project, const Progress& progress = {});
Manifest inspect(const Path& file);
Path defaultDirectory(const Project& project);
void install(const Options& options, const Progress& progress = {});
Manifest installed();
void uninstall(const Progress& progress = {});
}
