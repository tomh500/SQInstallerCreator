#include "SQ/UI.h"

int app(int, char**) {
    using namespace sq;
    bool silent = false;
    try {
        auto args = arguments();
        silent = std::ranges::find(args, L"--silent") != args.end();
        require(args.empty() || (silent && args.size() == 1), "仅支持 --silent");
        // 从资源管理器启动时，当前工作目录可能正是要清理的应用目录。
        auto system = known(FOLDERID_System);
        checkWin(SetCurrentDirectoryW(system.c_str()), system);
        if (silent) {
            uninstall();
            return ok;
        }
        auto p = installed().app;
        ui::Application application;
        ui::Window window({"卸载 " + p.name, {490, 246}, false});
        ui::Label status(window, "将保留新增和修改过的文件。");
        status.position(24, 108).size(442, 26);
        ui::ProgressBar bar(window);
        bar.position(24, 146).size(442, 8).hide();
        ui::Button action(window, "确认卸载"), close(window, "取消");
        action.position(296, 180).size(170, 41);
        close.position(160, 180).size(120, 41);
        style(action, true);
        style(close);
        Task task;
        int code = cancelled;
        close.on_click([&] { application.quit(); });
        action.on_click([&] {
            close.hide();
            action.enabled(false);
            bar.show();
            task.start(uninstall);
        });
        ui::start_timer(70, [&] {
            try {
                if (!task.poll(bar, status)) return;
                status.text("卸载完成");
                code = ok;
            } catch (const std::exception& e) {
                code = errorCode(e);
                ui::message(window, "卸载失败", message(e));
                status.text("卸载未完成");
            }
            action.hide();
            close.position(346, 180).text("关闭").show();
        });
        window.on_paint([&](ui::Canvas& c) {
            c.fill_rect({{0, 0}, {490, 246}}, ui::colors::white);
            brand(c, 24, 22);
            text(c, 102, 23, 360, "卸载 " + p.name, 21, ink, true);
            text(c, 102, 59, 360, p.version + "   /   " + p.publisher, 13, gray);
        });
        window.show();
        application.run();
        return code;
    } catch (const std::exception& e) {
        if (!silent) displayError(e);
        return errorCode(e);
    }
}
