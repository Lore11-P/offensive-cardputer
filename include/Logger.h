#pragma once

#include <Arduino.h>








namespace logger {

namespace detail {

constexpr size_t kLineLen = 256;



void writeLine(char level, const char* fmt, ...)
    __attribute__((format(printf, 2, 3)));

}  

template <typename... Args>
inline void info(const char* fmt, const Args&... args) {
    detail::writeLine('I', fmt, args...);
}

template <typename... Args>
inline void warn(const char* fmt, const Args&... args) {
    detail::writeLine('W', fmt, args...);
}

template <typename... Args>
inline void error(const char* fmt, const Args&... args) {
    detail::writeLine('E', fmt, args...);
}

}  
