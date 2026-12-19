#pragma once

namespace navigation {


enum class Event {
    None,
    Up,      
    Down,    
    Left,    
    Right,   
    Select,  
    Back,    
    Text     
};

struct EventData {
    Event type = Event::None;
    char ch = 0;
};


void begin();


void update();


EventData poll();


bool pressed(char c);
bool enterPressed();
bool backPressed();

bool anyPressed();

bool backspacePressed();
bool backtickPressed();



void waitRelease();

#ifdef ORBIT_DIAG_REMOTE
void inject(Event type, char ch = 0);
#endif

}  
