#pragma once

#include <cstdint>







namespace powertimer {


void begin();


void activity();




void tick();



class Hold {
public:
    Hold();
    ~Hold();
    Hold(const Hold&) = delete;
    Hold& operator=(const Hold&) = delete;
};





void powerOff();


uint32_t timeoutSeconds();

}  
