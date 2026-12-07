cmake_minimum_required(VERSION 3.21)
project(LyndsCorpMusicStudio VERSION 1.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets Multimedia)
find_package(PkgConfig REQUIRED)
pkg_check_modules(FLUIDSYNTH REQUIRED IMPORTED_TARGET fluidsynth)

add_executable(lynds-corp-music-studio
    src/main.cpp
)

target_link_libraries(lynds-corp-music-studio PRIVATE
    Qt6::Widgets
    Qt6::Multimedia
    PkgConfig::FLUIDSYNTH
)

target_compile_options(lynds-corp-music-studio PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wpedantic -Wconversion -Wshadow>
)

install(TARGETS lynds-corp-music-studio RUNTIME DESTINATION bin)
install(FILES lynds-corp-music-studio.desktop DESTINATION share/applications)
