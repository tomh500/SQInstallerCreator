#include "SQ/Internal.h"
#include <iostream>

int app(int, char**) {
    using namespace sq;
    SetConsoleOutputCP(CP_UTF8);
    try {
        auto args = arguments();
        require(args.size() == 2 || (args.size() == 4 && args[0] == L"build" && args[2] == L"--output"),
                "SQInstaller build 项目 [--output 目录] | validate 项目 | inspect Setup.exe");
        if (args[0] == L"inspect") {
            std::cout << encode(inspect(args[1])).dump(2) << '\n';
        } else {
            Project p = load(args[1]);
            if (args[0] == L"build") {
                if (args.size() == 4) p.output = (fs::absolute(args[3]) / p.output.filename()).lexically_normal();
                build(p);
                std::cout << utf8(p.output) << "  " << fs::file_size(p.output) << " bytes\n";
            } else {
                require(args[0] == L"validate", "未知命令");
                auto m = validate(p);
                std::cout << m.files.size() << " files, " << m.total << " bytes\n";
            }
        }
        return ok;
    } catch (const sq::Error& e) { std::cerr << e.what() << '\n'; return e.code; }
      catch (const std::exception& e) { std::cerr << message(e) << '\n'; return ioError; }
}
