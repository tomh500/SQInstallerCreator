#pragma once
#include "SQ/UI.h"
#include <format>
#include <sstream>

namespace sq {
// 列表与打包调用同一份 validate，避免预览与实际收录规则产生差异。
class FileView {
    ui::Window& window;
    ui::TextBox rules;
    ui::Button apply;
    ui::Label summary;
    std::unique_ptr<ui::ListBox> files;
    std::shared_ptr<Manifest> scan;
    bool active = false;
public:
    explicit FileView(ui::Window& w) : window(w), rules(w), apply(w, "刷新"), summary(w) {
        rules.position(631, 169).size(247, 30).hide();
        apply.position(886, 168).size(72, 32).hide();
        summary.position(631, 477).size(327, 26).hide();
        style(apply);
    }
    void onRefresh(std::function<void()> fn) { apply.on_click(std::move(fn)); }
    void enable(bool value) { rules.enabled(value); apply.enabled(value); }
    void show(bool value) {
        active = value;
        rules.visible(value);
        apply.visible(value);
        summary.visible(value);
        if (files) files->visible(value);
        window.redraw();
    }
    bool visible() const { return active; }
    void reset(const Project& p) {
        std::string filters;
        for (auto& rule : p.exclude) filters += (filters.empty() ? "" : ";") + rule;
        rules.text(filters);
        files.reset();
        summary.text("");
        show(false);
    }
    std::vector<std::string> patterns() const {
        std::vector<std::string> result;
        std::istringstream input(rules.text());
        for (std::string part; std::getline(input, part, ';'); ) {
            auto first = part.find_first_not_of(' ');
            if (first != std::string::npos) result.push_back(part.substr(first, part.find_last_not_of(' ') - first + 1));
        }
        return result;
    }
    void start(Task& task, const Project& p) {
        files.reset();
        summary.text("扫描中");
        scan = std::make_shared<Manifest>();
        task.start([p, result = scan](const Progress& fn) { *result = validate(p, fn); });
    }
    void finish() {
        ui::WidgetOptions options;
        options.position = {631, 211};
        options.size = {327, 255};
        for (auto& [file, bytes] : scan->files) {
            if (options.items.size() == 2000) break;
            options.items.push_back(utf8(file));
        }
        files = std::make_unique<ui::ListBox>(window, options);
        summary.text(std::format("{} 个文件    {:.2f} MiB{}", scan->files.size(), scan->total / 1048576.0,
                                 scan->files.size() > 2000 ? "    显示前 2000 项" : ""));
        scan.reset();
    }
    void failed() { summary.text("扫描未完成"); scan.reset(); }
};
}
