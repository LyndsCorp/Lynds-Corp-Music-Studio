# Lynds Corp Music Studio 🎵

**Lynds Corp Music Studio (LCMS)** es un estudio musical de escritorio escrito en **C++17 + Qt 6**, con **FluidSynth** como motor de síntesis y **Qt Multimedia** para enviar el audio al dispositivo predeterminado de KDE. Está pensado para que puedas empezar a crear música rápidamente y, al mismo tiempo, sacar mucho partido a los instrumentos de tus SoundFonts.

## Instalar dependencias

Ejecuta:
``` bash
sudo apt install fluid-soundfont-gm
```
Para instalar un `.sf2` con muchos instrumentos.
Este se instalará en
```
/usr/share/sounds/sf2/
```
Con el nombre de
```
FluidR3_GM.sf2
```

## Funciones

### 🎹 SoundFonts e instrumentos

- Abrir archivos `.sf2` (también `.sf3` si la versión instalada de FluidSynth lo admite).
- Explorador de presets con búsqueda por nombre, banco o número de programa.
- Vista de banco y programa para cada instrumento.
- Teclado virtual para probar un preset antes de aplicarlo a una pista.
- Botón para asignar un instrumento aleatorio a las pistas seleccionadas.
- Favoritos y etiquetas personalizadas para organizar los presets; se pueden filtrar y buscar por etiqueta.
- El programa recuerda el último SoundFont abierto y trata de cargarlo automáticamente al iniciar.
- Al abrir un proyecto, LCMS intenta localizar el SoundFont usando primero una ruta relativa al proyecto y después la ruta absoluta guardada.

### 🎼 Composición

- Hasta 15 pistas independientes.
- Selección múltiple de pistas con `Ctrl` + click (también admite rangos con `Shift`).
- Menú contextual con click derecho para cambiar instrumento, aleatorizar, renombrar, duplicar, silenciar, usar Solo o eliminar pistas.
- Al cambiar de pista con Solo activo, el Solo se desplaza a la pista enfocada.
- Instrumento, nombre, color y notas independientes por pista.
- Piano roll con el rango MIDI completo (0–127) y desplazamiento vertical.
- Selección múltiple de notas con `Ctrl` + click; otro `Ctrl` + click quita una nota de la selección.
- Arrastrar una nota seleccionada mueve el grupo completo; también se puede cambiar la duración del grupo desde un borde.
- Duplicar, borrar, silenciar, cuantizar y cambiar la velocidad de todas las notas seleccionadas.
- Menú contextual con click derecho para operar sobre una nota o sobre el grupo seleccionado.
- Ajuste de cuadrícula a negras, corcheas y semicorcheas.
- Tempo de 30 a 300 BPM y reproducción en bucle.

### 🎚️ Mezclador y efectos

- Volumen y panorama independientes por pista.
- Silencio y solo por pista.
- Envíos de reverb y chorus independientes por pista.
- Efectos globales de reverb y chorus con controles de sala, absorción, anchura, cantidad, voces, velocidad y profundidad.
- Ajuste de volumen maestro.

### 📤 Exportación y proyectos

- Exportar audio WAV estéreo de 16 bits.
- Exportar MIDI estándar tipo 1.
- Guardar y abrir proyectos `.lcms`.
- Especificación completa del formato para que una IA genere proyectos funcionales: `docs/FORMATO-LCMS.md`.
- Esquema JSON Schema 2020-12 para validar automáticamente los proyectos: `docs/FORMATO-LCMS.schema.json`.
- Los instrumentos que falten en un SoundFont se conservan y se notifican; LCMS no reemplaza silenciosamente sus programas.
- Guardado atómico de proyectos para reducir el riesgo de archivos incompletos.
- Compatibilidad de lectura con proyectos antiguos `.sonora` de la primera versión.
- Persistencia de sesión: recuerda el último proyecto, el SoundFont, el tamaño/estado de la ventana, el tema y el catálogo de favoritos/etiquetas.
- Tema claro y oscuro.

## Dependencias en Debian / Ubuntu / LyndsOS

```bash
sudo apt update
sudo apt install build-essential cmake pkg-config qt6-base-dev qt6-multimedia-dev libfluidsynth-dev
```

## Compilar

Desde la carpeta del proyecto:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
```

Ejecutar:

```bash
./lynds-corp-music-studio
```

## Primeros pasos

1. Abre **Lynds Corp Music Studio**.
2. Pulsa **📂 Abrir SF2** y selecciona tu SoundFont.
3. En **🔎 Explorar instrumentos**, busca un preset y pruébalo con el teclado virtual.
4. Pulsa **✅ Usar en pista** para asignarlo a la pista seleccionada.
5. Dibuja notas en el piano roll. La posición horizontal controla el momento, la altura representa la nota y la longitud representa su duración.
6. Añade pistas para melodía, bajo, acordes y percusión afinada.
7. Ajusta cada pista en el mezclador y configura los efectos globales.
8. Guarda el proyecto como `.lcms` y exporta WAV o MIDI cuando esté listo.

## Atajos

| Atajo | Acción |
|---|---|
| `Espacio` | Reproducir / detener |
| `Ctrl + N` | Nuevo proyecto |
| `Ctrl + O` | Abrir SoundFont |
| `Ctrl + Shift + O` | Abrir proyecto |
| `Ctrl + S` | Guardar proyecto |
| `Ctrl + Shift + S` | Guardar como |
| `Ctrl + E` | Exportar WAV |
| `Ctrl + D` | Duplicar las notas seleccionadas del piano roll |
| `Supr` / `Retroceso` | Borrar las notas seleccionadas |
| `M` | Silenciar / activar las notas seleccionadas |

## Configuración de usuario

Las preferencias de Lynds Corp Music Studio se guardan en `~/.config/LyndsCorp`, dentro de la sección `[Lynds Corp Music Studio]`. El archivo se comparte con las demás aplicaciones de Lynds Corp, por lo que las secciones de otros programas se conservan. Se almacenan ahí el tema, la geometría de ventana, la última sesión, los favoritos y las etiquetas de instrumentos.

## Persistencia del SoundFont

El archivo `.lcms` **no copia el SoundFont dentro del proyecto**: guarda una ruta relativa (cuando es posible) y una ruta absoluta de respaldo. Además, la aplicación almacena en la configuración del usuario la última ruta SF2 utilizada. Así, al iniciar, puede recuperar el mismo SoundFont sin tener que seleccionarlo otra vez. Si mueves el proyecto o el SoundFont, aparecerá un diálogo para localizarlo.

## Limitaciones conocidas

- La aplicación necesita que el SoundFont original siga disponible; no incrusta ni redistribuye archivos SF2.
- El audio en tiempo real usa `QAudioSink` y el dispositivo de salida predeterminado de KDE/Qt Multimedia. En Linux, Qt Multimedia utiliza PipeWire o PulseAudio; ya no se crea un controlador de audio propio de FluidSynth ni se intenta abrir ALSA directamente. Instala `qt6-multimedia-dev` para compilar esta versión.
- El editor trabaja en compás 4/4. Todavía no incluye automatización, edición de muestras SF2, capas de presets ni importación MIDI.
- Las funciones de efectos usan los efectos integrados de FluidSynth; algunos presets pueden tener modulaciones propias dentro del SoundFont.

## Licencia

GPL-3.0-or-later. Consulta `LICENSE`.
