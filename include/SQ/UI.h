#pragma once
#include <NinaModern>
#include <nina/native.h>
#include "Internal.h"
#include <atomic>
#include <future>
#include <mutex>

namespace sq {
namespace ui = NinaUI;
constexpr ui::Color ink{34, 31, 40}, gray{92, 91, 104}, rose{179, 66, 116}, line{232, 228, 234};
inline void style(ui::Button& b, bool primary = false) {
    ui::modern::Theme theme;
    theme.accent = rose;
    theme.radius = 7;
    ui::modern::apply(b, primary ? ui::modern::Style::Accent : ui::modern::Style::Standard, theme);
}
inline void text(ui::Canvas& c, int x, int y, int width, const std::string& label,
                 float size = 14, ui::Color color = ink, bool bold = false) {
    c.font({"Microsoft YaHei UI", size, bold}).draw_text({{x, y}, {width, int(size * 1.65)}}, label, color);
}
inline void brand(ui::Canvas& c, int x, int y) {
    c.fill_rounded_rect({{x, y}, {62, 62}}, 14, {251, 227, 237});
    for (int i = 2; i >= 0; --i) {
        int top = y + 15 + i * 8;
        c.fill_rounded_rect({{x + 14 + i * 2, top}, {34 - i * 4, 15}}, 5, rose);
        c.fill_rounded_rect({{x + 17 + i * 2, top + 3}, {28 - i * 4, 9}}, 3, {251, 227, 237});
    }
}
class IconView {
    Icon icon;
    ui::Label label;
public:
    IconView(ui::Window& window, int x, int y) : label(window) {
        label.position(x, y).size(62, 62).hide();
        auto child = static_cast<HWND>(ui::native::handle(label));
        SetWindowLongPtrW(child, GWL_STYLE, WS_CHILD | SS_ICON | SS_CENTERIMAGE | SS_REALSIZEIMAGE);
    }
    void visible(bool show) { label.visible(show && bool(icon)); }
    void set(const std::string& encoded) {
        auto child = static_cast<HWND>(ui::native::handle(label));
        RECT r{};
        GetClientRect(child, &r);
        auto next = makeIcon(encoded, std::clamp<int>(r.right, 1, 512));
        SendMessageW(child, STM_SETIMAGE, IMAGE_ICON, reinterpret_cast<LPARAM>(next.get()));
        icon = std::move(next);
        visible(true);
    }
};
inline void displayError(const std::exception& e) {
    MessageBoxW(nullptr, wide(message(e)).c_str(), L"SQInstallerCreator", MB_OK | MB_ICONERROR);
}
inline int errorCode(const std::exception& e) {
    auto error = dynamic_cast<const Error*>(&e);
    return error ? error->code : ioError;
}
// 工作线程只写进度快照。UI 线程定期读取实际字节数，退出窗口时请求取消并等待清理。
class Task {
    std::atomic_bool stop{false};
    std::mutex mutex;
    std::string status;
    int percent = 0;
    std::future<void> worker;
public:
    ~Task() {
        cancel();
        if (running()) worker.wait();
    }
    bool running() const { return worker.valid(); }
    void cancel() { stop = true; }
    void start(std::function<void(const Progress&)> fn) {
        require(!running(), "任务正在执行");
        stop = false;
        status = "准备中";
        percent = 0;
        worker = std::async(std::launch::async, [this, fn = std::move(fn)] {
            fn([this](Size done, Size total, const std::string& label) {
                std::lock_guard lock(mutex);
                status = label;
                percent = total ? int(done * 100 / total) : 0;
                return !stop.load();
            });
        });
    }
    bool poll(ui::ProgressBar& bar, ui::Label& label) {
        if (!running()) return false;
        std::string current;
        int value;
        {
            std::lock_guard lock(mutex);
            current = status;
            value = percent;
        }
        bar.value(value);
        label.text(current);
        if (worker.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        worker.get();
        bar.value(100);
        return true;
    }
};
}
