#include "SQ/Internal.h"
#include <format>

namespace sq {
std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    require(!s.contains('\0') && s.size() < INT_MAX, "字符串包含空字符或过长");
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), nullptr, 0);
    require(n > 0, "无效的 UTF-8");
    std::wstring result(n, L' ');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), result.data(), n);
    return result;
}
std::string utf8(const Path& path) {
    auto u = path.u8string();
    return {reinterpret_cast<const char*>(u.data()), u.size()};
}
std::string message(const std::exception& error) {
    if (auto e = dynamic_cast<const fs::filesystem_error*>(&error))
        return std::format("文件系统错误 {}  {}", e->code().value(), utf8(e->path1()));
    return error.what();
}
void checkWin(BOOL result, const Path& path) {
    if (!result) {
        auto code = GetLastError();
        throw Error(ioError, std::format("Windows 错误 {}  {}", code, utf8(path)));
    }
}
Path module() {
    std::wstring buffer(32768, 0);
    auto n = GetModuleFileNameW(nullptr, buffer.data(), DWORD(buffer.size()));
    require(n && n < buffer.size(), "无法定位程序", ioError);
    buffer.resize(n);
    return buffer;
}
Path known(REFKNOWNFOLDERID id) {
    PWSTR p{};
    require(SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)), "无法定位系统文件夹", ioError);
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> holder(p, CoTaskMemFree);
    return p;
}
Path uniquePath(const Path& parent) {
    GUID id{};
    wchar_t name[40]{};
    require(SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id, name, 40), "无法生成临时名称", ioError);
    return parent / (std::wstring(L".sq-") + name);
}
std::vector<std::wstring> arguments() {
    checkWin(SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32), L"System32");
    int count = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    require(args && count, "无法解析命令行");
    std::unique_ptr<void, decltype(&LocalFree)> guard(args, LocalFree);
    return {args + 1, args + count};
}
bool equal(const Path& a, const Path& b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}
void relativePath(const Path& path) {
    auto s = path.native();
    require(!s.empty() && s.size() <= 1024 && !path.has_root_path() &&
            !s.contains(L"\\\\") && !s.contains(L"//"), "路径必须为相对路径: " + utf8(path));
    int depth = 0;
    for (auto& part : path) {
        auto name = part.native();
        require(++depth <= 64 && !name.empty() && name.size() <= 255 &&
                name.back() != L' ' && name.back() != L'.' &&
                name.find_first_of(L"<>:\"|?*") == name.npos &&
                std::ranges::none_of(name, [](wchar_t c) { return c < 32; }),
                "不安全的路径: " + utf8(path));
        auto base = name.substr(0, name.find(L'.'));
        while (!base.empty() && base.back() == L' ') base.pop_back();
        bool device = equal(base, L"CON") || equal(base, L"NUL") || equal(base, L"AUX") ||
                      equal(base, L"PRN") || equal(base, L"CONIN$") || equal(base, L"CONOUT$");
        if (base.size() == 4 && (equal(base.substr(0, 3), L"COM") || equal(base.substr(0, 3), L"LPT")))
            device |= std::wstring_view(L"0123456789¹²³").contains(base.back());
        require(!device, "设备名不能用作文件名: " + utf8(part));
    }
}
void checkPlain(const Path& path, bool directory) {
    auto a = GetFileAttributesW(path.c_str());
    checkWin(a != INVALID_FILE_ATTRIBUTES, path);
    require(!(a & FILE_ATTRIBUTE_REPARSE_POINT) && bool(a & FILE_ATTRIBUTE_DIRECTORY) == directory,
            "拒绝重解析点或异常文件: " + utf8(path), conflict);
}
Guards pin(const Path& directory, bool create) {
    require(directory.is_absolute() && directory.root_name().native().size() == 2 &&
            GetDriveTypeW(directory.root_path().c_str()) == DRIVE_FIXED, "仅支持本地固定磁盘");
    Guards guards;
    auto current = directory.root_path();
    if (directory == current) return guards;
    relativePath(directory.relative_path());
    for (auto& part : directory.relative_path()) {
        current /= part;
        if (create && !CreateDirectoryW(current.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
            checkWin(FALSE, current);
        auto h = CreateFileW(current.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        checkWin(h != INVALID_HANDLE_VALUE, current);
        guards.emplace_back(h);
        checkPlain(current, true);
    }
    return guards;
}
void checkTarget(const Path& path) {
    require(path.is_absolute() && path.has_filename() && path != path.root_path(), "请选择独立的安装目录");
    relativePath(path.relative_path());
    for (auto folder : {&FOLDERID_Windows, &FOLDERID_ProgramFiles, &FOLDERID_ProgramFilesX86, &FOLDERID_ProgramData}) {
        auto base = known(*folder);
        for (Path p = path; p.has_filename(); p = p.parent_path()) {
            std::error_code error;
            require(!equal(base, p) && !fs::equivalent(base, p, error), "当前用户模式禁止写入系统目录");
        }
    }
}

File::File(const Path& path, bool create) {
    auto raw = CreateFileW(path.c_str(), create ? GENERIC_WRITE : GENERIC_READ,
                           create ? 0 : FILE_SHARE_READ, nullptr, create ? CREATE_NEW : OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    checkWin(raw != INVALID_HANDLE_VALUE, path);
    h.reset(raw);
    BY_HANDLE_FILE_INFORMATION info{};
    checkWin(GetFileInformationByHandle(raw, &info), path);
    require(!(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)),
            "非普通文件: " + utf8(path), conflict);
}
void File::read(void* buffer, size_t bytes) const {
    DWORD n{};
    require(bytes <= MAXDWORD && ReadFile(h.get(), buffer, DWORD(bytes), &n, nullptr) && n == bytes,
            "读取失败或数据被截断", corrupt);
}
void File::write(const void* buffer, size_t bytes) const {
    DWORD n{};
    require(bytes <= MAXDWORD && WriteFile(h.get(), buffer, DWORD(bytes), &n, nullptr) && n == bytes,
            "写入失败，请检查空间和权限", ioError);
}
Size File::length() const {
    LARGE_INTEGER n{};
    checkWin(GetFileSizeEx(h.get(), &n), L"GetFileSizeEx");
    return Size(n.QuadPart);
}
void File::seek(Size position) const {
    LARGE_INTEGER pos{};
    pos.QuadPart = LONGLONG(position);
    checkWin(SetFilePointerEx(h.get(), pos, nullptr, FILE_BEGIN), L"Seek");
}
void File::flush() const { checkWin(FlushFileBuffers(h.get()), L"Flush"); }

Hash::Hash() {
    require(BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &h, nullptr, 0, nullptr, 0, 0) >= 0,
            "SHA-256 初始化失败", ioError);
}
Hash::~Hash() { BCryptDestroyHash(h); }
void Hash::add(const void* data, size_t size) {
    auto bytes = static_cast<const unsigned char*>(data);
    require(size <= MAXDWORD && BCryptHashData(h, const_cast<PUCHAR>(bytes), ULONG(size), 0) >= 0,
            "SHA-256 计算失败", ioError);
}
Digest Hash::finish() {
    Digest value{};
    require(BCryptFinishHash(h, value.data(), ULONG(value.size()), 0) >= 0, "SHA-256 失败", ioError);
    return value;
}
Digest hashText(const std::string& s) {
    Hash hash;
    hash.add(s.data(), s.size());
    return hash.finish();
}
std::string hex(const Digest& value) {
    std::string out;
    for (auto byte : value) out += std::format("{:02x}", byte);
    return out;
}
std::string hashFile(const Path& path) {
    File f(path);
    Hash hash;
    std::vector<char> buffer(block);
    for (Size left = f.length(); left;) {
        auto n = std::min<Size>(buffer.size(), left);
        f.read(buffer.data(), n);
        hash.add(buffer.data(), n);
        left -= n;
    }
    return hex(hash.finish());
}
std::string readText(const Path& path) {
    File f(path);
    require(f.length() <= maxJson, "配置或清单超过 16 MiB");
    std::string result(f.length(), 0);
    f.read(result.data(), result.size());
    return result;
}
void writeText(const Path& path, const std::string& text) {
    File f(path, true);
    f.write(text.data(), text.size());
    f.flush();
}
void publish(const Path& temp, const Path& dest, bool replace) {
    for (int retry = 0; ; ++retry) {
        if (MoveFileExW(temp.c_str(), dest.c_str(), MOVEFILE_WRITE_THROUGH |
                        (replace ? MOVEFILE_REPLACE_EXISTING : 0))) return;
        auto code = GetLastError();
        if (!replace || retry >= 10 || (code != ERROR_ACCESS_DENIED && code != ERROR_SHARING_VIOLATION)) {
            SetLastError(code);
            checkWin(FALSE, dest);
        }
        Sleep(100);
    }
}
Com::Com() {
    require(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)), "COM 初始化失败", ioError);
}
}
