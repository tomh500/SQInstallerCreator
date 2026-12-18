#include "SQ/Internal.h"
#include <wrl/client.h>
#include <format>

namespace sq {
namespace {
std::wstring keyName(const Project& p) {
    return (p.registerApplication ? L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\"
                                  : L"Software\\SQInstallerCreator\\Installed\\") + wide(p.id);
}
struct Key {
    HKEY h{};
    ~Key() { if (h) RegCloseKey(h); }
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
void registerInstall(const Manifest& m, const Path& root, const std::string& digest) {
    auto& p = m.app;
    Key key;
    DWORD disposition{};
    require(RegCreateKeyExW(HKEY_CURRENT_USER, keyName(p).c_str(), 0, nullptr, 0, KEY_WRITE, nullptr,
                            &key.h, &disposition) == ERROR_SUCCESS, "无法创建当前用户安装记录", ioError);
    require(disposition == REG_CREATED_NEW_KEY, "此应用 ID 已存在，请先卸载原版本", conflict);
    try {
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
    } catch (...) {
        unregisterInstall(p);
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
