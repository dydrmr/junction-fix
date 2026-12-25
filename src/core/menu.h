// The mod's own menu: a list of items, moved through with the number pad. To add a command, add an Item in mod.cpp.
#pragma once
#include <functional>
#include <string>
#include <vector>

class Menu {
public:
    struct Item {
        std::string label;
        std::function<void(int)> use;      // gets the option picked, 0 for an item without options
        std::vector<std::string> options;  // none: a command that Select runs
        std::function<int()> current;      // the option that's on now, when there are options
    };
    enum class Key { Up, Down, Left, Right, Select, Back };

    static Item command(std::string label, std::function<void()> run);
    static Item onOff(std::string label, std::function<bool()> get, std::function<void(bool)> set);

    void add(Item item) { items_.push_back(std::move(item)); }
    void press(Key key);  // Left and Right pick an option, Select the next one or runs the command, Back closes
    void open() { open_ = true; }
    void close() { open_ = false; }
    bool isOpen() const { return open_; }

    size_t selected() const { return selected_; }
    size_t size() const { return items_.size(); }
    const std::string& label(size_t item) const { return items_[item].label; }
    std::string value(size_t item) const;  // the option that's on, empty for a command

private:
    std::vector<Item> items_;
    size_t selected_ = 0;
    bool open_ = false;
};
