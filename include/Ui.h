#pragma once

#include <string>
#include <vector>


namespace ui {

void message(const std::string& title, const std::vector<std::string>& lines,
             const std::string& parent = "", const std::string& hint = "ENTER/ESC = torna");


bool confirm(const std::string& title, const std::vector<std::string>& lines,
             const std::string& parent = "");


bool legalWarning(const std::string& activity, const std::vector<std::string>& extra = {},
                  const std::string& parent = "");

void waitAnyKey(const std::string& title, const std::string& parent = "");


void drawScreen(const std::string& title, const std::string& parent,
                const std::vector<std::string>& lines, const std::string& hint,
                uint16_t accent = 0);

}  
