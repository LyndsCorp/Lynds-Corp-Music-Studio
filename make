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
    echo -e "${NJ}Variables opcionales en .lmake:${NC}"
    echo "  BUILD_DIR       → Directorio de build normal    (defecto: build)"
    echo "  BUILD_DIR_SAN   → Directorio de build sanitizer (defecto: \${BUILD_DIR}-san)"
    echo "  OUTPUT_FILENAME → Nombre del ejecutable de salida (requerido en modo g++/clang++)"
    echo "  CXXFLAGS        → Flags extra de compilación (opcional)"
    echo "  LDFLAGS         → Flags extra de enlazado      (opcional)"
    exit 0
fi

# ============================
#  Cargar .lmake
# ============================
CENV_LOADED=false
if [ -f .lmake ]; then
    echo -e "${LC}[Lynds Corp]${NC} Cargando variables desde .lmake..."
    set -a
    # shellcheck disable=SC1091
    . ./.lmake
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
#  Requerir .lmake para build
# ============================
if [ "$CENV_LOADED" != true ]; then
    echo -e "${ERR}[ERROR]${NC} No existe .lmake en el directorio actual."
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

# Nunca permitir 0 (p.ej. 1 core / 2 = 0)
[ "$CPU_CORES" -lt 1 ] && CPU_CORES=1

echo -e "${LC}[Lynds Corp]${NC} Usando ${NJ}$CPU_CORES${NC} procesadores."

# ============================
#  Verificar variable COMPILER
# ============================
if [ -z "$COMPILER" ]; then
    echo -e "${ERR}[ERROR]${NC} La variable COMPILER no está definida en .lmake."
    echo -e "${LC}[Lynds Corp]${NC} Define la variable COMPILER con estos posibles valores: 'g++', 'clang++', 'ninja' o 'make'."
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
#  Lógica según COMPILER
# ============================
case "$COMPILER" in

    ninja)
        if ! command -v ninja >/dev/null 2>&1; then
            echo -e "${ERR}[ERROR]${NC} ninja no está instalado."
            exit 1
        fi
        if ! command -v cmake >/dev/null 2>&1; then
            echo -e "${ERR}[ERROR]${NC} cmake no está instalado."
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
        if ! command -v make >/dev/null 2>&1; then
            echo -e "${ERR}[ERROR]${NC} make no está instalado."
            exit 1
        fi
        if ! command -v cmake >/dev/null 2>&1; then
            echo -e "${ERR}[ERROR]${NC} cmake no está instalado."
            exit 1
        fi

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
        # ---- Parsing en bash puro ----
        REALCOMP="${COMPILER%% *}"
        OPTFLAGS=""
        if [[ "$COMPILER" =~ -O[0-3] ]]; then
            OPTFLAGS="${BASH_REMATCH[0]}"
        fi

        if ! command -v "$REALCOMP" >/dev/null 2>&1; then
            echo -e "${ERR}[ERROR]${NC} El compilador '$REALCOMP' no está en PATH."
            exit 1
        fi

        if [ -z "$OUTPUT_FILENAME" ]; then
            echo -e "${ERR}[ERROR]${NC} La variable OUTPUT_FILENAME no está definida en .lmake."
            echo -e "${LC}[Lynds Corp]${NC} Define OUTPUT_FILENAME con el nombre del ejecutable de salida."
            exit 1
        fi

        # ---- Verificar src/ ----
        SRC_DIR="$PROJECT_DIR/src"
        if [ ! -d "$SRC_DIR" ]; then
            echo -e "${ERR}[ERROR]${NC} No existe el directorio '$SRC_DIR'."
            exit 1
        fi

        echo -e "${LC}[Lynds Corp]${NC} Salida: ${NJ}$OUTPUT_FILENAME${NC}"
        echo -e "${LC}[Lynds Corp]${NC} Flags de optimización: ${OPTFLAGS:-<ninguno>}"
        echo -e "${LC}[Lynds Corp]${NC} Flags de sanitizers: ${SAN_FLAGS:-<ninguno>}"
        [ -n "$CXXFLAGS" ] && echo -e "${LC}[Lynds Corp]${NC} CXXFLAGS: ${NJ}$CXXFLAGS${NC}"
        [ -n "$LDFLAGS"  ] && echo -e "${LC}[Lynds Corp]${NC} LDFLAGS:  ${NJ}$LDFLAGS${NC}"

        # ---- Recoger fuentes ----
        OBJ_FILES=()
        ALL_CPP=()
        while IFS= read -r -d '' f; do ALL_CPP+=("$f"); done < <(find "$SRC_DIR" -name '*.cpp' -print0)

        if [ "${#ALL_CPP[@]}" -eq 0 ]; then
            echo -e "${ERR}[ERROR]${NC} No se encontraron archivos .cpp en '$SRC_DIR'."
            exit 1
        fi

        # ---- Compilar ----
        echo -e "${LC}[Lynds Corp]${NC} Compilando ${NJ}${#ALL_CPP[@]}${NC} fuentes con ${NJ}$CPU_CORES${NC} procesadores..."

        FAILED=0
        for f in "${ALL_CPP[@]}"; do
            rel="${f#"$SRC_DIR"/}"
            rel="${rel//\//_}"
            obj="${rel%.cpp}.o"
            OBJ_FILES+=("$obj")

            # shellcheck disable=SC2086
            "$REALCOMP" -std=c++17 -Wall -Wextra -Wpedantic -Wshadow -fPIE \
                -I"$SRC_DIR" $CXXFLAGS $OPTFLAGS $SAN_FLAGS -c "$f" -o "$obj" &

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
        echo -e "${LC}[Lynds Corp]${NC} Enlazando → ${NJ}$OUTPUT_FILENAME${NC}..."
        # shellcheck disable=SC2086
        "$REALCOMP" "${OBJ_FILES[@]}" -o "$PROJECT_DIR/$OUTPUT_FILENAME" \
            $LDFLAGS $SAN_FLAGS
        ;;

    *)
        echo -e "${ERR}[ERROR]${NC} COMPILER '$COMPILER' no soportado."
        exit 1
        ;;
esac

echo -e "${LC}✔ Build completo${NC}"
