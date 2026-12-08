#pragma once

#include <string>
#include <vector>








namespace textinput {

struct Field {
    const char* label = "";
    std::string value;
    size_t maxLen = 32;
    bool secret = false;   
    bool numeric = false;  
};


bool edit(const std::string& title, const std::string& parent,
          std::vector<Field>& fields);


bool parseFloat(const std::string& text, float& out);
bool parseInt(const std::string& text, long& out);

}  
