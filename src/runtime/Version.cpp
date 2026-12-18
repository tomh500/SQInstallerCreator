#include "SQ/Internal.h"

namespace sq {
namespace {
using Parts = std::vector<std::string_view>;
bool numeric(std::string_view s) {
    return !s.empty() && s.find_first_not_of("0123456789") == s.npos;
}
Parts split(std::string_view s, bool prerelease) {
    Parts result;
    for (;;) {
        auto dot = s.find('.');
        auto part = s.substr(0, dot);
        require(numeric(part) || (prerelease && !part.empty() &&
            part.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") == part.npos),
            "无法比较版本号，请使用 1.2.3 或 1.2.3-beta.1 格式", conflict);
        result.push_back(part);
        if (dot == s.npos) return result;
        s.remove_prefix(dot + 1);
    }
}
struct Version {
    Parts core, pre;
    explicit Version(std::string_view s) {
        if (s.starts_with('v') || s.starts_with('V')) s.remove_prefix(1);
        s = s.substr(0, s.find('+'));
        auto dash = s.find('-');
        core = split(s.substr(0, dash), false);
        if (dash != s.npos) pre = split(s.substr(dash + 1), true);
    }
};
// 数字段去前导零后先比较长度，避免整数溢出和 1.10 被排在 1.9 前面。
int comparePart(std::string_view a, std::string_view b) {
    if (numeric(a) != numeric(b)) return numeric(a) ? -1 : 1;
    if (numeric(a)) {
        while (a.size() > 1 && a.front() == '0') a.remove_prefix(1);
        while (b.size() > 1 && b.front() == '0') b.remove_prefix(1);
        if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    }
    return a.compare(b);
}
int compareVersions(const std::string& next, const std::string& previous) {
    if (next == previous) return 0;
    Version a(next), b(previous);
    for (size_t i = 0; i < std::max(a.core.size(), b.core.size()); ++i) {
        int result = comparePart(i < a.core.size() ? a.core[i] : "0", i < b.core.size() ? b.core[i] : "0");
        if (result) return result;
    }
    if (a.pre.empty() != b.pre.empty()) return a.pre.empty() ? 1 : -1;
    for (size_t i = 0; i < std::min(a.pre.size(), b.pre.size()); ++i)
        if (auto result = comparePart(a.pre[i], b.pre[i])) return result;
    return int(a.pre.size()) - int(b.pre.size());
}
}

Handle lockApplication(const Project& app) {
    auto name = wide(app.id);
    for (auto& ch : name) if (ch >= L'a' && ch <= L'z') ch -= L'a' - L'A';
    Handle lock(CreateMutexW(nullptr, FALSE, (L"Local\\SQInstaller." + name).c_str()));
    auto error = GetLastError();
    require(lock && error != ERROR_ALREADY_EXISTS, "此应用正在安装或卸载，请稍后重试", conflict);
    return lock;
}

std::optional<PreviousInstall> findInstall(const Project& app) {
    auto root = registeredDirectory(app);
    if (root.empty()) return {};
    checkTarget(root);
    auto guards = pin(root);
    auto text = readText(root / receipt);
    auto record = Json::parse(text);
    auto manifest = decode(record);
    auto digest = hex(hashText(text));
    require(equal(wide(app.id), wide(manifest.app.id)), "应用 ID 与原安装记录不一致", conflict);
    checkRegistration(manifest.app, root, digest);
    auto comparison = compareVersions(app.version, manifest.app.version);
    return PreviousInstall{root, std::move(manifest), std::move(record), digest, comparison};
}
}
