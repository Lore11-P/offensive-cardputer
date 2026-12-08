#pragma once

#include <functional>
#include <string>



struct MenuItem {
    std::string label;
    std::string icon;
    std::function<void()> action;
    bool enabled = true;

    MenuItem() = default;
    MenuItem(std::string label_, std::string icon_, std::function<void()> action_, bool enabled_ = true)
        : label(std::move(label_)), icon(std::move(icon_)), action(std::move(action_)), enabled(enabled_) {
    }
};
