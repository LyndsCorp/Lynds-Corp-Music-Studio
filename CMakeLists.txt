cmake_minimum_required(VERSION 3.21)

project(LyndsCorpMusicStudio VERSION 2.0.0 LANGUAGES CXX)

# ============================
# Configuración de C++
# ============================

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)

# ============================
# Directorios de salida
# ============================

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}")

# ============================
# Dependencias
# ============================

find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets Multimedia)
find_package(PkgConfig REQUIRED)

pkg_check_modules(FLUIDSYNTH REQUIRED IMPORTED_TARGET fluidsynth)

# ============================
# Ejecutable
# ============================

add_executable(lynds-corp-music-studio
    src/main.cpp

    src/model/project.cpp

    src/audio/audio_engine.cpp
    src/audio/transport.cpp

    src/io/project_file.cpp
    src/io/exporter.cpp

    src/ui/piano_roll.cpp
    src/ui/mixer_view.cpp
    src/ui/dialogs.cpp
    src/ui/main_window.cpp
    src/ui/settings_utils.h
)

# ============================
# Includes
# ============================

target_include_directories(lynds-corp-music-studio PRIVATE
    src
)

# ============================
# Enlazado
# ============================

target_link_libraries(lynds-corp-music-studio PRIVATE
    Qt6::Widgets
    Qt6::Multimedia
    PkgConfig::FLUIDSYNTH
)

# ============================
# Opciones de compilación
# ============================

target_compile_options(lynds-corp-music-studio PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wpedantic -Wshadow>
)

# ============================
# Instalación
# ============================

install(TARGETS lynds-corp-music-studio
    RUNTIME DESTINATION bin
)

install(FILES lynds-corp-music-studio.desktop
    DESTINATION share/applications
)
