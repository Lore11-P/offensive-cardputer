#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "MenuItem.h"



class MenuManager {
public:
    explicit MenuManager(std::string title, std::string parent = "");

    void addItem(std::string label, std::string icon, std::function<void()> action,
                 bool enabled = true);
    void addItem(MenuItem item);
    void addSeparator(const std::string& label = "");
    void setItems(std::vector<MenuItem> items);
    void setHint(const std::string& hint);

    
    
    void setGrid(uint8_t columns = 3);
    bool gridMode() const { return mode_ == Mode::Grid; }

    
    
    void setCarousel();
    bool carouselMode() const { return mode_ == Mode::Carousel; }

    
    
    void setTextHandler(std::function<bool(char)> handler);

    
    
    
    static void setRootContext(const char* context);

    
    
    void run(bool allowBack = true);
    void draw();

    int selectedIndex() const;

    
    
    void selectIndex(int index);

    const std::vector<MenuItem>& items() const;

private:
    enum class Mode { List, Grid, Carousel };

    bool selectable(int index) const;
    void moveSelection(int delta, bool animate = false);
    void moveGrid(int dx, int dy);
    void ensureVisible();
    int rowsPerPage() const;
    int gridColumns() const;
    int gridRows() const;
    int pageSize() const;
    void drawBody();
    void drawStatus();
    std::string trailingText() const;
    void drawList();
    void drawGrid();
    void drawCarousel();

    std::vector<MenuItem> items_;
    std::string title_;
    std::string parent_;
    std::string hint_;
    std::function<bool(char)> textHandler_;
    int selected_ = 0;
    int top_ = 0;
    int visibleRows_ = 4;
    Mode mode_ = Mode::List;
    uint8_t requestedColumns_ = 3;
    int carouselDir_ = 0;
    int carouselAnim_ = 0;
};
