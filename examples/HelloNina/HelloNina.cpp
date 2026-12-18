#include <windows.h>
#include <string_view>

int main() {
    if (!std::wstring_view(GetCommandLineW()).contains(L"--smoke"))
        MessageBoxW(nullptr, L"你好，世界！\nこんにちは、世界！", L"HelloNina", MB_OK);
    return 0;
}
