cmake_minimum_required(VERSION 3.22.1)
project("espmod")

add_library(
        espmod
        SHARED
        esp_mod.cpp
)

find_library(
        log-lib
        log
)

target_link_libraries(
        espmod
        ${log-lib}
)
