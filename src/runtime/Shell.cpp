#include "SQ/Internal.h"
#include <wrl/client.h>
#include <format>
#include <ktmw32.h>
#pragma comment(lib, "KtmW32.lib")

namespace sq {
namespace {
std::wstring keyName(const Project& p, bool visible) {
    return (visible ? L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\"
                    : L"Software\\SQInstallerCreator\\Installed\\") + wide(p.id);
}
std::wstring keyName(const Project& p) { return keyName(p, p.registerApplication); }
struct Key {
    HKEY h{};
    void close() { if (h) RegCloseKey(h); h = nullptr; }
    ~Key() { close(); }
    void text(const wchar_t* name, const std::wstring& value) {
        require(RegSetValueExW(h, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                               DWORD((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS, "注册表写入失败", ioError);
    }
    void number(const wchar_t* name, DWORD value) {
        require(RegSetValueExW(h, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof value)
                == ERROR_SUCCESS, "注册表写入失败", ioError);
    }
    std::wstring read(const wchar_t* name) {
        std::wstring value(32768, 0);
        DWORD bytes = DWORD(value.size() * sizeof(wchar_t));
        require(RegGetValueW(h, nullptr, name, RRF_RT_REG_SZ, nullptr, value.data(), &bytes) == ERROR_SUCCESS,
                "找不到安装记录", conflict);
        value.resize(wcslen(value.c_str()));
        return value;
    }
};
}
Path registeredDirectory(const Project& app) {
    Path root;
    for (bool visible : {true, false}) {
        Key key;
        auto status = RegOpenKeyExW(HKEY_CURRENT_USER, keyName(app, visible).c_str(), 0, KEY_READ, &key.h);
        if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) continue;
        require(status == ERROR_SUCCESS && root.empty(), "无法唯一识别应用安装记录", conflict);
        root = key.read(L"InstallLocation");
        require(!root.empty() && !key.read(L"SQManifestSHA256").empty(), "缺少安装记录", conflict);
    }
    return root;
}
Path shortcut(const Project& p, bool desktop) {
    return known(desktop ? FOLDERID_Desktop : FOLDERID_Programs) / (wide(p.name) + L".lnk");
}
void createLink(const Project& p, const Path& root, const Path& link) {
    Microsoft::WRL::ComPtr<IShellLinkW> shell;
    Microsoft::WRL::ComPtr<IPersistFile> persist;
    auto exe = root / p.entry;
    auto locks = pin(link.parent_path());
    auto temp = uniquePath(link.parent_path()).wstring() + L".lnk";
    require(SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&shell))) &&
            SUCCEEDED(shell->SetPath(exe.c_str())) && SUCCEEDED(shell->SetWorkingDirectory(exe.parent_path().c_str())) &&
            SUCCEEDED(shell->SetIconLocation(exe.c_str(), 0)) && SUCCEEDED(shell.As(&persist)),
            "不能初始化快捷方式", ioError);
    try {
        require(SUCCEEDED(persist->Save(temp.c_str(), TRUE)), "保存快捷方式失败", ioError);
        publish(temp, link, false);
    } catch (...) { DeleteFileW(temp.c_str()); throw; }
}
void unregisterInstall(const Project& app) {
    require(RegDeleteKeyW(HKEY_CURRENT_USER, keyName(app).c_str()) == ERROR_SUCCESS, "无法移除注册表项", ioError);
}
void registerInstall(const Manifest& m, const Path& root, const std::string& digest,
                     const PreviousInstall* previous) {
    auto& p = m.app;
    Handle transaction;
    Key key;
    DWORD disposition{};
    if (previous) {
        // 只在最后提交 HKCU 变动。写任意字段失败时，关闭未提交事务即可保留旧记录。
        const auto& old = previous->manifest.app;
        checkRegistration(old, root, previous->digest);
        auto raw = CreateTransaction(nullptr, nullptr, 0, 0, 0, 0, nullptr);
        checkWin(raw != INVALID_HANDLE_VALUE, root);
        transaction.reset(raw);
        bool sameKey = old.registerApplication == p.registerApplication;
        require(RegCreateKeyTransactedW(HKEY_CURRENT_USER, keyName(p).c_str(), 0, nullptr, 0,
                    KEY_WRITE | KEY_QUERY_VALUE, nullptr, &key.h, &disposition, raw, nullptr) == ERROR_SUCCESS,
                "无法更新当前用户安装记录", ioError);
        require(disposition == DWORD(sameKey ? REG_OPENED_EXISTING_KEY : REG_CREATED_NEW_KEY),
                "安装记录发生变化", conflict);
        if (sameKey) {
            require(key.read(L"SQManifestSHA256") == wide(previous->digest), "安装记录发生变化", conflict);
        } else {
            require(RegDeleteKeyTransactedW(HKEY_CURRENT_USER, keyName(old).c_str(), 0, 0, raw, nullptr)
                    == ERROR_SUCCESS, "无法迁移安装记录", ioError);
        }
    } else {
        require(RegCreateKeyExW(HKEY_CURRENT_USER, keyName(p).c_str(), 0, nullptr, 0, KEY_WRITE, nullptr,
                                &key.h, &disposition) == ERROR_SUCCESS, "无法创建当前用户安装记录", ioError);
        require(disposition == REG_CREATED_NEW_KEY, "此应用 ID 已存在", conflict);
    }
    auto write = [&] {
        key.text(L"InstallLocation", root.wstring());
        key.text(L"SQManifestSHA256", wide(digest));
        if (!p.registerApplication) return;
        key.text(L"DisplayName", wide(p.name));
        key.text(L"DisplayVersion", wide(p.version));
        key.text(L"Publisher", wide(p.publisher));
        key.text(L"DisplayIcon", L"\"" + (root / p.entry).wstring() + L"\",0");
        auto command = L"\"" + (root / remover).wstring() + L"\"";
        key.text(L"UninstallString", command);
        key.text(L"QuietUninstallString", command + L" --silent");
        key.number(L"EstimatedSize", DWORD((m.total + 1023) / 1024));
        key.number(L"NoModify", 1);
        key.number(L"NoRepair", 1);
        SYSTEMTIME now{};
        GetLocalTime(&now);
        key.text(L"InstallDate", std::format(L"{:04}{:02}{:02}", now.wYear, now.wMonth, now.wDay));
        if (!p.website.empty()) key.text(L"URLInfoAbout", wide(p.website));
        else if (previous) {
            auto status = RegDeleteValueW(key.h, L"URLInfoAbout");
            require(status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND, "无法更新网站地址", ioError);
        }
    };
    try {
        write();
        key.close();
        if (transaction) checkWin(CommitTransaction(transaction.get()), root);
    } catch (...) {
        if (!previous) unregisterInstall(p);
        throw;
    }
}
void checkRegistration(const Project& app, const Path& root, const std::string& digest) {
    Key key;
    require(RegOpenKeyExW(HKEY_CURRENT_USER, keyName(app).c_str(), 0, KEY_READ, &key.h) == ERROR_SUCCESS &&
            equal(key.read(L"InstallLocation"), root) && key.read(L"SQManifestSHA256") == wide(digest),
            "目录或清单与当前用户安装记录不一致", conflict);
}
}
