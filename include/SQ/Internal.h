#pragma once
#include "Installer.h"
#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <shellapi.h>
#include <array>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <nlohmann/json.hpp>

namespace sq {
using Json = nlohmann::json;
using Digest = std::array<unsigned char, 32>;
constexpr Size maxData = 32ull << 30;
constexpr Size maxJson = 16ull << 20;
constexpr size_t maxFiles = 50000;
constexpr auto receipt = L".sq-install.json";
constexpr auto remover = L"Uninstall.exe";
constexpr auto block = 128 * 1024;

inline void require(bool condition, const std::string& message, ExitCode code = invalid) {
    if (!condition) throw Error(code, message);
}
inline void report(const Progress& fn, Size n, Size total, const std::string& text) {
    if (fn && !fn(n, total, text)) throw Error(cancelled, "操作已取消");
}
std::wstring wide(const std::string& s);
std::string utf8(const Path& path);
Path module();
Path known(REFKNOWNFOLDERID id);
Path uniquePath(const Path& parent);
std::vector<std::wstring> arguments();
std::string message(const std::exception& error);
void checkWin(BOOL result, const Path& path);
bool equal(const Path& a, const Path& b);
void relativePath(const Path& path);
void validateApp(const Project& app);
void checkPlain(const Path& path, bool directory);
void checkTarget(const Path& path);
struct CloseHandleFn { void operator()(HANDLE h) const { CloseHandle(h); } };
using Handle = std::unique_ptr<void, CloseHandleFn>;
struct DestroyIconFn { void operator()(HICON h) const { DestroyIcon(h); } };
using Icon = std::unique_ptr<std::remove_pointer_t<HICON>, DestroyIconFn>;
constexpr WORD setupIconId = 101;
std::vector<BYTE> iconPixels(const std::string& encoded, int edge, bool premultiplied);
void writeSetupIcons(const Path& runtime, const std::string& encoded);
Icon makeIcon(const std::string& encoded, int edge);
// 逐级打开目录且不共享 DELETE，持有期间阻止重命名/替换已检查的父目录。
using Guards = std::vector<Handle>;
Guards pin(const Path& directory, bool create = false);
struct File {
    Handle h;
    explicit File(const Path& path, bool create = false);
    void read(void* buffer, size_t bytes) const;
    void write(const void* buffer, size_t bytes) const;
    Size length() const;
    void seek(Size position) const;
    void flush() const;
};
struct Hash {
    BCRYPT_HASH_HANDLE h{};
    Hash();
    Hash(const Hash&) = delete;
    ~Hash();
    void add(const void* data, size_t size);
    Digest finish();
};
Digest hashText(const std::string& s);
std::string hex(const Digest& value);
std::string hashFile(const Path& path);
std::string readText(const Path& path);
void writeText(const Path& path, const std::string& text);
void publish(const Path& temp, const Path& dest, bool replace);
Json metadata(const Project& project);
Project parseMetadata(const Json& j);
Json encode(const Manifest& manifest);
Manifest decode(const Json& json);

// Windows x64 为小端。固定宽度、不使用指针或 size_t，尾部按版本解析。
struct Footer {
    std::array<char, 8> magic{'S','Q','I','N','S','T','0','1'};
    std::uint32_t version = 1, bytes = 112;
    Size manifestOffset{}, manifestSize{}, payloadOffset{}, payloadSize{};
    Digest payloadHash{}, manifestHash{};
};
static_assert(sizeof(Footer) == 112);
struct Package {
    File file;
    Footer footer;
    Manifest manifest;
    explicit Package(const Path& path);
    void verify(const Progress& fn);
    Json extract(const Path& stage, const Progress& fn);
};
void checkZstd(size_t result);
struct Com {
    Com();
    ~Com() { CoUninitialize(); }
};
Path shortcut(const Project& p, bool desktop);
void createLink(const Project& p, const Path& root, const Path& link);
struct PreviousInstall {
    Path root;
    Manifest manifest;
    Json record;
    std::string digest;
    int comparison = 0;
};
Handle lockApplication(const Project& app);
Path registeredDirectory(const Project& app);
std::optional<PreviousInstall> findInstall(const Project& app);
void updateInstall(const PreviousInstall& old, const Manifest& next, const Path& stage,
                   Json& record, const Options& options, const Progress& fn);
void registerInstall(const Manifest& manifest, const Path& root, const std::string& digest,
                     const PreviousInstall* previous = nullptr);
void checkRegistration(const Project& app, const Path& root, const std::string& digest);
void unregisterInstall(const Project& app);
}
