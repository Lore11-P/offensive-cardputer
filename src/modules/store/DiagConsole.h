#pragma once




namespace diagconsole {

#ifndef ORBIT_DIAG_CONSOLE
#define ORBIT_DIAG_CONSOLE 0
#endif

#if ORBIT_DIAG_CONSOLE
void begin();


void pause();
void resume();
#else
inline void begin() {}
inline void pause() {}
inline void resume() {}
#endif

}  
