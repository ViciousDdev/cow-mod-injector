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

# Executavel auxiliar que injeta a libespmod.so via ptrace (executado como root).
add_executable(
        injector
        injector.cpp
)

set_target_properties(injector PROPERTIES
        OUTPUT_NAME "injector"
        POSITION_INDEPENDENT_CODE ON
)

# Copia o executavel com nome .so para o diretorio de libs nativas, fazendo
# com que o Gradle o empacote no APK em lib/arm64-v8a/libinjector.so.
add_custom_command(TARGET injector POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy
                $<TARGET_FILE:injector>
                ${CMAKE_LIBRARY_OUTPUT_DIRECTORY}/libinjector.so
)
