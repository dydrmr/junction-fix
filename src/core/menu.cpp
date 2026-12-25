#include "menu.h"

Menu::Item Menu::command(std::string label, std::function<void()> run) {
    return {std::move(label), [run = std::move(run)](int) { run(); }, {}, {}};
}

Menu::Item Menu::onOff(std::string label, std::function<bool()> get, std::function<void(bool)> set) {
    return {std::move(label), [set = std::move(set)](int option) { set(option == 1); }, {"off", "on"},
            [get = std::move(get)] { return get() ? 1 : 0; }};
}

std::string Menu::value(size_t item) const {
    const Item& i = items_[item];
    return i.options.empty() ? "" : i.options[static_cast<size_t>(i.current())];
}

void Menu::press(Key key) {
    if (!open_ || items_.empty()) return;
    const size_t count = items_.size();
    const Item& item = items_[selected_];
    const int options = static_cast<int>(item.options.size());
    switch (key) {
        case Key::Up: selected_ = (selected_ + count - 1) % count; break;
        case Key::Down: selected_ = (selected_ + 1) % count; break;
        case Key::Back: close(); break;
        case Key::Select: item.use(options ? (item.current() + 1) % options : 0); break;
        case Key::Left:
        case Key::Right: {
            if (!options) break;
            const int next = item.current() + (key == Key::Left ? -1 : 1);
            if (next >= 0 && next < options) item.use(next);
            break;
        }
    }
}
