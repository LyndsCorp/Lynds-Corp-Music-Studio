#!/bin/bash

set -e

# Colores
LC="\e[38;5;46m"   # Lynds Corp verde
NJ="\e[38;5;27m"   # Ninja azul
ERR="\e[91m"
NC="\e[0m"

# ============================
#  Comandos especiales
# ============================

if [ "$1" = "help" ]; then
    echo -e "${LC}Lynds Corp Build System${NC}"
    echo -e "${NJ}Comandos disponibles:${NC}"
    echo "  ${0}            → Compilar"
    echo "  ${0} clean      → Eliminar carpeta build/"
    echo "  ${0} sanitize   → Compilar con sanitizers (ASan + UBSan)"
    echo "  ${0} help       → Mostrar esta ayuda"
    exit 0
fi

if [ "$1" = "clean" ]; then
    echo -e "${LC}[Lynds Corp]${NC} Limpiando build/"
    rm -rf build
    exit 0
fi

SANITIZE_MODE=false
if [ "$1" = "sanitize" ]; then
    SANITIZE_MODE=true
    echo -e "${LC}[Lynds Corp]${NC} Modo SANITIZE activado (ASan + UBSan)"
fi

# ============================
#  Cargar .env del directorio
# ============================
if [ -f .env ]; then
    echo -e "${LC}[Lynds Corp]${NC} Cargando variables desde .env..."
    export $(grep -v '^#' .env | xargs)
else
    echo -e "${ERR}[ERROR]${NC} No existe .env en el directorio actual."
    exit 1
fi

# ============================
#  Procesar CPU_CORES
# ============================
TOTAL_PROC=$(nproc)

if [ -z "$CPU_CORES" ]; then
    CPU_CORES=$((TOTAL_PROC / 2))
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
    echo -e "${ERR}[ERROR]${NC} La variable COMPILER no está definida en .env."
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
#  Preparar carpeta build
# ============================
echo -e "${LC}[Lynds Corp]${NC} Preparando entorno de build..."

if [ ! -d build ]; then
    echo -e "${LC}[Lynds Corp]${NC} Creando carpeta build..."
    mkdir build
fi

cd build

# ============================
#  Lógica según COMPILER
# ============================

case "$COMPILER" in

    ninja)
        if ! command -v ninja >/dev/null 2>&1; then
            echo -e "${ERR}[ERROR]${NC} ninja no está instalado."
            exit 1
        fi

        if [ ! -f build.ninja ] || [ "$SANITIZE_MODE" = true ]; then
            echo -e "${LC}[Lynds Corp]${NC} Generando CMake (sanitize=$SANITIZE_MODE)..."
            cmake -G Ninja .. -DCMAKE_CXX_FLAGS="$SAN_FLAGS"
        else
            echo -e "${NJ}[Ninja]${NC} build.ninja encontrado → usando configuración existente."
        fi

        echo -e "${NJ}[Ninja]${NC} Compilando con $CPU_CORES procesadores..."
        ninja -j"$CPU_CORES"
        ;;

    make)
        echo -e "${LC}[Lynds Corp]${NC} Generando Makefile con CMake..."
        cmake .. -DCMAKE_CXX_FLAGS="$SAN_FLAGS"
        echo -e "${LC}[Lynds Corp]${NC} Compilando con make -j$CPU_CORES..."
        make -j"$CPU_CORES"
        ;;

    g++* | clang++*)
        REALCOMP=$(echo "$COMPILER" | awk '{print $1}')
        OPTFLAGS=$(echo "$COMPILER" | grep -o '\-O[0-3]' || echo "")

        if ! command -v "$REALCOMP" >/dev/null 2>&1; then
            echo -e "${ERR}[ERROR]${NC} El compilador '$REALCOMP' no está en PATH."
            exit 1
        fi

        echo -e "${LC}[Lynds Corp]${NC} Flags de optimización: ${OPTFLAGS}"
        echo -e "${LC}[Lynds Corp]${NC} Flags de sanitizers: ${SAN_FLAGS}"

        SRC_FILES=$(ls ../src/*.cpp)

        echo -e "${LC}[Lynds Corp]${NC} Compilando con $CPU_CORES procesadores..."

        for f in $SRC_FILES; do
            "$REALCOMP" $OPTFLAGS $SAN_FLAGS -c "$f" `pkg-config --cflags Qt6Widgets Qt6Gui Qt6Core` &
            while [ "$(jobs | wc -l)" -ge "$CPU_CORES" ]; do
                sleep 0.1
            done
        done

        wait

        echo -e "${LC}[Lynds Corp]${NC} Enlazando..."
        "$REALCOMP" *.o -o app `pkg-config --libs Qt6Widgets Qt6Gui Qt6Core` $SAN_FLAGS
        ;;

    *)
        echo -e "${ERR}[ERROR]${NC} COMPILER '$COMPILER' no soportado."
        exit 1
        ;;
esac

echo -e "${LC}✔ Build completo${NC}"
