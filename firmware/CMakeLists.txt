cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
option(ORBIT_DIAG_REMOTE "Controllo remoto della UI via seriale (solo test)" OFF)
project(orbitos VERSION 3.0.0)
