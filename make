#!/bin/bash

# Script de compilación de proyectos C++ de Lynds Corp

# MIT License
#
# Copyright (c) 2026 David Baña Szymaniak
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in all
# copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
# SOFTWARE.

set -e

# Valores por defecto
BUILD_DIR="${BUILD_DIR:-build}"
BUILD_DIR_SAN="${BUILD_DIR_SAN:-${BUILD_DIR}-san}"
CPU_CORES_DIVISION=2

# Colores
LC="\e[38;5;46m"   # Lynds Corp verde
NJ="\e[38;5;27m"   # Ninja azul
ERR="\e[91m"
NC="\e[0m"

PROJECT_DIR="$(pwd)"

# ============================
#  Comandos especiales
# ============================
if [ "$1" = "help" ]; then
    echo -e "${LC}Lynds Corp Build System${NC}"
    echo -e "${NJ}Comandos disponibles:${NC}"
    echo "  ${0}            → Compilar"
    echo "  ${0} clean      → Eliminar carpetas de build (\$BUILD_DIR y \$BUILD_DIR_SAN)"
    echo "  ${0} sanitize   → Compilar con sanitizers (ASan + UBSan)"
    echo "  ${0} help       → Mostrar esta ayuda"
    echo
    echo -e "${NJ}Variables opcionales en .cenv:${NC}"
    echo "  BUILD_DIR       → Directorio de build normal    (defecto: .build)"
    echo "  BUILD_DIR_SAN   → Directorio de build sanitizer (defecto: \${BUILD_DIR}-san)"
    exit 0
fi

# ============================
#  Cargar .cenv
# ============================
CENV_LOADED=false
if [ -f .cenv ]; then
    echo -e "${LC}[Lynds Corp]${NC} Cargando variables desde .cenv..."
    set -a
    # shellcheck disable=SC1091
    . ./.cenv
    set +a
    CENV_LOADED=true
fi

# ============================
#  clean
# ============================
if [ "$1" = "clean" ]; then
    echo -e "${LC}[Lynds Corp]${NC} Limpiando: ${NJ}$BUILD_DIR${NC}, ${NJ}$BUILD_DIR_SAN${NC}"
    rm -rf "$BUILD_DIR" "$BUILD_DIR_SAN"
    exit 0
fi

# ============================
#  sanitize
# ============================
SANITIZE_MODE=false
if [ "$1" = "sanitize" ]; then
    SANITIZE_MODE=true
    echo -e "${LC}[Lynds Corp]${NC} Modo SANITIZE activado (ASan + UBSan)"
fi

# ============================
#  Requerir .cenv para build
# ============================
if [ "$CENV_LOADED" != true ]; then
    echo -e "${ERR}[ERROR]${NC} No existe .cenv en el directorio actual."
    exit 1
fi

# ============================
#  Procesar CPU_CORES
# ============================
TOTAL_PROC=$(nproc)

if [ -z "$CPU_CORES" ]; then
    CPU_CORES=$((TOTAL_PROC / CPU_CORES_DIVISION))
elif [ "$CPU_CORES" -gt "$TOTAL_PROC" ]; then
    CPU_CORES=$TOTAL_PROC
elif [ "$CPU_CORES" -le 0 ]; then
    CPU_CORES=1
fi

echo -e "${LC}[Lynds Corp]${NC} Usando ${NJ}$CPU_CORES${NC} procesadores."

# ============================
#  Verificar variable COMPILER
# ============================
if [ -z "$COMPILER" ]; then
    echo -e "${ERR}[ERROR]${NC} La variable COMPILER no está definida en .cenv."
    echo -e "${LC}[Lynds Corp]${NC} Define la variable COMPILER con estos posibles valores: 'g++', 'clang++', 'ninja' o 'cmake'."
    exit 1
fi

echo -e "${LC}[Lynds Corp]${NC} Compilador seleccionado: ${NJ}$COMPILER${NC}"

# ============================
#  Flags de sanitizers
# ============================
SAN_FLAGS=""
if [ "$SANITIZE_MODE" = true ]; then
    SAN_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -g"
fi

# ============================
#  Verificar herramientas base
# ============================
if ! command -v cmake >/dev/null 2>&1; then
    echo -e "${ERR}[ERROR]${NC} cmake no está instalado."
    exit 1
fi

# ============================
#  Seleccionar directorio activo y preparar
# ============================
if [ "$SANITIZE_MODE" = true ]; then
    ACTIVE_BUILD_DIR="$BUILD_DIR_SAN"
else
    ACTIVE_BUILD_DIR="$BUILD_DIR"
fi

echo -e "${LC}[Lynds Corp]${NC} Preparando entorno de ${NJ}$ACTIVE_BUILD_DIR${NC}..."
mkdir -p "$ACTIVE_BUILD_DIR"
cd "$ACTIVE_BUILD_DIR"

# ============================
#  Helper: localizar herramientas de Qt6
# ============================
find_qt_tool() {
    local tool="$1" dir
    command -v "${tool}6"     >/dev/null 2>&1 && { command -v "${tool}6";     return 0; }
    command -v "${tool}-qt6"  >/dev/null 2>&1 && { command -v "${tool}-qt6";  return 0; }
    if command -v qtpaths6 >/dev/null 2>&1; then
        dir=$(qtpaths6 --query QT_HOST_LIBEXECS 2>/dev/null || true)
        [ -n "$dir" ] && [ -x "$dir/$tool" ] && { echo "$dir/$tool"; return 0; }
    fi
    dir=$(pkg-config --variable=libexecdir Qt6Core 2>/dev/null || true)
    [ -n "$dir" ] && [ -x "$dir/$tool" ] && { echo "$dir/$tool"; return 0; }
    command -v "$tool" >/dev/null 2>&1 && { command -v "$tool"; return 0; }
    for dir in /usr/lib/qt6/libexec /usr/lib/qt6/bin /usr/libexec; do
        [ -x "$dir/$tool" ] && { echo "$dir/$tool"; return 0; }
    done
    return 1
}

# ============================
#  Lógica según COMPILER
# ============================
case "$COMPILER" in

    ninja)
        if ! command -v ninja >/dev/null 2>&1; then
            echo -e "${ERR}[ERROR]${NC} ninja no está instalado."
            exit 1
        fi

        CMAKE_ARGS=()
        if [ -n "$SAN_FLAGS" ]; then
            CMAKE_ARGS+=(-DCMAKE_CXX_FLAGS="$SAN_FLAGS")
            CMAKE_ARGS+=(-DCMAKE_EXE_LINKER_FLAGS="$SAN_FLAGS")
        fi

        if [ ! -f build.ninja ]; then
            echo -e "${LC}[Lynds Corp]${NC} Generando CMake (sanitize=$SANITIZE_MODE)..."
            cmake -G Ninja "$PROJECT_DIR" "${CMAKE_ARGS[@]}"
        else
            echo -e "${NJ}[Ninja]${NC} build.ninja encontrado → usando configuración existente."
        fi

        echo -e "${NJ}[Ninja]${NC} Compilando con $CPU_CORES procesadores..."
        ninja -j"$CPU_CORES"
        ;;

    make)
        CMAKE_ARGS=()
        if [ -n "$SAN_FLAGS" ]; then
            CMAKE_ARGS+=(-DCMAKE_CXX_FLAGS="$SAN_FLAGS")
            CMAKE_ARGS+=(-DCMAKE_EXE_LINKER_FLAGS="$SAN_FLAGS")
        fi

        if [ ! -f Makefile ]; then
            echo -e "${LC}[Lynds Corp]${NC} Generando Makefile con CMake..."
            cmake "$PROJECT_DIR" "${CMAKE_ARGS[@]}"
        else
            echo -e "${LC}[Lynds Corp]${NC} Makefile existente → reusando configuración."
        fi
        echo -e "${LC}[Lynds Corp]${NC} Compilando con make -j$CPU_CORES..."
        make -j"$CPU_CORES"
        ;;

    g++* | clang++*)
        REALCOMP=$(echo "$COMPILER" | awk '{print $1}')
        OPTFLAGS=$(echo "$COMPILER" | grep -oE '\-O[0-3]' || true)

        if ! command -v "$REALCOMP" >/dev/null 2>&1; then
            echo -e "${ERR}[ERROR]${NC} El compilador '$REALCOMP' no está en PATH."
            exit 1
        fi

        if ! command -v pkg-config >/dev/null 2>&1; then
            echo -e "${ERR}[ERROR]${NC} pkg-config no está instalado."
            exit 1
        fi

        MOC_BIN=$(find_qt_tool moc) || { echo -e "${ERR}[ERROR]${NC} moc de Qt6 no encontrado (¿qt6-base-dev-tools?)."; exit 1; }
        RCC_BIN=$(find_qt_tool rcc) || true
        UIC_BIN=$(find_qt_tool uic) || true

        echo -e "${LC}[Lynds Corp]${NC} moc: ${NJ}$MOC_BIN${NC}"
        [ -n "$RCC_BIN" ] && echo -e "${LC}[Lynds Corp]${NC} rcc: ${NJ}$RCC_BIN${NC}"
        [ -n "$UIC_BIN" ] && echo -e "${LC}[Lynds Corp]${NC} uic: ${NJ}$UIC_BIN${NC}"
        echo -e "${LC}[Lynds Corp]${NC} Flags de optimización: ${OPTFLAGS}"
        echo -e "${LC}[Lynds Corp]${NC} Flags de sanitizers: ${SAN_FLAGS}"

        read -r -a QT_CFLAGS <<< "$(pkg-config --cflags Qt6Widgets Qt6Gui Qt6Core Qt6Multimedia)"
        read -r -a QT_LIBS   <<< "$(pkg-config --libs   Qt6Widgets Qt6Gui Qt6Core Qt6Multimedia)"
        read -r -a FS_CFLAGS <<< "$(pkg-config --cflags fluidsynth)"
        read -r -a FS_LIBS   <<< "$(pkg-config --libs   fluidsynth)"

        SRC_DIR="$PROJECT_DIR/src"
        GENERATED_CPP=()

        # ---- uic ----
        if [ -n "$UIC_BIN" ]; then
            while IFS= read -r -d '' ui; do
                base=$(basename "${ui%.ui}")
                "$UIC_BIN" "$ui" -o "ui_${base}.h"
                echo -e "${LC}[Lynds Corp]${NC} uic: $(basename "$ui") → ui_${base}.h"
            done < <(find "$SRC_DIR" -name '*.ui' -print0 2>/dev/null)
        fi

        # ---- rcc ----
        if [ -n "$RCC_BIN" ]; then
            while IFS= read -r -d '' qrc; do
                base=$(basename "${qrc%.qrc}")
                "$RCC_BIN" "$qrc" -o "qrc_${base}.cpp"
                GENERATED_CPP+=("qrc_${base}.cpp")
                echo -e "${LC}[Lynds Corp]${NC} rcc: $(basename "$qrc") → qrc_${base}.cpp"
            done < <(find "$SRC_DIR" -name '*.qrc' -print0 2>/dev/null)
        fi

        # ---- moc ----
        MOC_EXTRA=(-I"$SRC_DIR" -I.)
        for f in "${QT_CFLAGS[@]}"; do
            case "$f" in
                -D*|-I*) MOC_EXTRA+=("$f") ;;
            esac
        done

        while IFS= read -r -d '' hdr; do
            if grep -qE 'Q_OBJECT|Q_GADGET' "$hdr"; then
                rel="${hdr#"$SRC_DIR"/}"
                rel="${rel%.*}"
                rel="${rel//\//_}"
                out="moc_${rel}.cpp"
                "$MOC_BIN" "${MOC_EXTRA[@]}" "$hdr" -o "$out"
                GENERATED_CPP+=("$out")
                echo -e "${LC}[Lynds Corp]${NC} moc: $(basename "$hdr") → $out"
            fi
        done < <(find "$SRC_DIR" \( -name '*.h' -o -name '*.hpp' \) -print0)

        # ---- Compilar ----
        echo -e "${LC}[Lynds Corp]${NC} Compilando con $CPU_CORES procesadores..."

        OBJ_FILES=()
        ALL_CPP=()
        while IFS= read -r -d '' f; do ALL_CPP+=("$f"); done < <(find "$SRC_DIR" -name '*.cpp' -print0)
        for g in "${GENERATED_CPP[@]}"; do ALL_CPP+=("./$g"); done

        FAILED=0
        for f in "${ALL_CPP[@]}"; do
            rel="${f#./}"
            rel="${rel#"$SRC_DIR"/}"
            rel="${rel//\//_}"
            obj="${rel%.cpp}.o"
            OBJ_FILES+=("$obj")

            "$REALCOMP" -std=c++17 -Wall -Wextra -Wpedantic -Wshadow -fPIE \
                -I"$SRC_DIR" -I. "${QT_CFLAGS[@]}" "${FS_CFLAGS[@]}" \
                $OPTFLAGS $SAN_FLAGS -c "$f" -o "$obj" &

            while [ "$(jobs -rp | wc -l)" -ge "$CPU_CORES" ]; do
                if ! wait -n; then FAILED=1; break; fi
            done
            [ "$FAILED" = 1 ] && break
        done

        if [ "$FAILED" = 0 ] && ! wait; then FAILED=1; fi
        if [ "$FAILED" = 1 ]; then
            echo -e "${ERR}[ERROR]${NC} Falló la compilación."
            exit 1
        fi

        # ---- Enlazar ----
        echo -e "${LC}[Lynds Corp]${NC} Enlazando..."
        "$REALCOMP" "${OBJ_FILES[@]}" -o "$PROJECT_DIR/lynds-corp-music-studio" \
            "${QT_LIBS[@]}" "${FS_LIBS[@]}" $SAN_FLAGS
        ;;

    *)
        echo -e "${ERR}[ERROR]${NC} COMPILER '$COMPILER' no soportado."
        exit 1
        ;;
esac

echo -e "${LC}✔ Build completo${NC}"
