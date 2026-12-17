# Especificación del formato de proyecto `.lcms`

**Formato:** Lynds Corp Music Studio Project
**Identificador:** `LyndsCorpMusicStudioProject`
**Versión actual:** `2`
**Codificación:** JSON en UTF-8
**Extensión:** `.lcms`
**Motor de audio:** FluidSynth + SoundFont externo (`.sf2` o `.sf3`, según la compilación instalada)

Este documento es la especificación de referencia para crear, leer, modificar y validar proyectos `.lcms`. Describe la estructura del documento, los nombres de campos, las unidades, los rangos, la asignación MIDI y las reglas de compatibilidad del formato. Está dirigido a desarrolladores y usuarios que necesiten generar o interpretar proyectos LCMS sin ambigüedad.

---

## 1. Reglas esenciales

1. Un `.lcms` es un **documento JSON**, no un MIDI renombrado ni un archivo ZIP.
2. El documento se guarda en UTF-8. No se permiten comentarios, comas finales, `NaN`, `Infinity` ni valores `undefined`.
3. La versión canónica actual es `2`. Los proyectos nuevos deben incluir siempre `"version": 2`.
4. Cada pista contiene una lista `notes`. Cada nota usa números MIDI y posiciones expresadas en pulsos de negra (*beats*).
5. El instrumento de una pista se identifica mediante `bank` y `preset`. `preset` es un número MIDI **de base cero**, entre 0 y 127.
6. El SoundFont no se incrusta en el proyecto. El archivo debe existir en el equipo que vaya a reproducirlo.
7. Los nombres de pistas, colores y nombres de compás son metadatos visuales. No cambian el sonido por sí mismos.
8. No deben añadirse propiedades como `instrument`, `midiProgram`, `tempo`, `duration`, `timeSignature` o `tracks[].program` como sustituto del esquema canónico. La única excepción compatible es `program`, descrita en la sección 4.3.

Los proyectos anteriores que no incluyan `version` se siguen interpretando como proyectos v2 heredados. Si `version` está presente, debe tener valor numérico entero exactamente igual a `2`; no se aceptan `2.5` ni cadenas como `"2"`. Las versiones desconocidas se rechazan para evitar interpretar silenciosamente otro esquema.

## 2. Estructura completa de nivel superior

Un proyecto v2 contiene estas propiedades:

| Propiedad | Tipo JSON | Obligatoria en proyectos nuevos | Significado |
|---|---|---:|---|
| `magic` | string | Sí | Debe ser `"LCMS"`. |
| `format` | string | Sí | Debe ser `"LyndsCorpMusicStudioProject"`. |
| `version` | integer | Sí | Debe ser `2`. |
| `bpm` | number | Sí | Tempo en pulsos de negra por minuto, entre 30 y 300. |
| `volume` | number | Sí | Ganancia maestra entre 0.0 y 1.0. |
| `loop` | boolean | Sí | Indica si la reproducción en tiempo real vuelve al principio al terminar. |
| `soundfontRelative` | string | Sí | Ruta relativa al directorio del `.lcms`; puede ser `""`. |
| `soundfontAbsolute` | string | Sí | Ruta absoluta de respaldo; puede ser `""`. |
| `effects` | object | Sí | Ajustes globales de reverb y chorus. |
| `tracks` | array | Sí | Entre 1 y 15 pistas. |
| `barNames` | array | Sí | Nombres opcionales de compases; puede estar vacío. |

No se debe añadir una propiedad de duración global. LCMS calcula la duración a partir de las notas y del mínimo de cuatro compases.

### 2.1 Cabecera mínima

```json
{
  "magic": "LCMS",
  "format": "LyndsCorpMusicStudioProject",
  "version": 2
}
```

La cabecera anterior sirve para identificar el formato, pero **no constituye por sí sola un proyecto musical completo**.

### 2.2 Tempo, volumen y bucle

- `bpm`: número entre `30` y `300`. Una negra dura `60 / bpm` segundos. El archivo admite decimales, aunque el control gráfico actual muestra y edita BPM enteros; para evitar redondeos visuales, es preferible usar un entero.
- `volume`: número entre `0.0` y `1.0`. Es la ganancia general del sintetizador, no el volumen individual de las pistas.
- `loop`: booleano. Afecta a la reproducción de LCMS. La exportación de audio representa una pasada de la canción, no repite indefinidamente el proyecto.

Valores predeterminados que usa el lector para proyectos antiguos cuando faltan estos campos: `bpm = 110.0`, `volume = 0.72`, `loop = true`.

## 3. SoundFont

El SoundFont contiene los timbres reales de los instrumentos. El proyecto solo guarda cómo localizarlo.

```json
{
  "soundfontRelative": "soundfonts/TimGM6mb.sf2",
  "soundfontAbsolute": "/usr/share/sounds/sf2/TimGM6mb.sf2"
}
```

Resolución de la ruta:

1. LCMS intenta `soundfontRelative`, resuelta desde la carpeta donde está el `.lcms`.
2. Si no existe, intenta `soundfontAbsolute`.
3. Si ninguna ruta apunta a un archivo válido, la aplicación puede recurrir al último SoundFont utilizado por esa instalación. Si tampoco existe esa ruta de sesión, el proyecto conserva sus notas, pero no puede reproducir ni exportar audio hasta cargar un SoundFont manualmente.

Reglas para generar proyectos:

- Si se indica un SoundFont concreto y su ruta, guarda ambas rutas cuando sea posible.
- Si no se conoce una ruta real, utiliza cadenas vacías. **No inventes rutas locales** ni supongas que todos los equipos tienen el mismo archivo.
- Para un proyecto portable, es preferible colocar el SoundFont junto al proyecto y usar una ruta relativa. El `.sf2` sigue siendo un archivo externo y debe distribuirse respetando su licencia.
- No guardes el nombre comercial del instrumento como si fuera el instrumento seleccionable. La selección real es `bank` + `preset`.

## 4. Pistas (`tracks`)

`tracks` es un array de entre 1 y 15 objetos. Cada pista representa un canal musical independiente: instrumento, mezcla y notas.

### 4.1 Propiedades de una pista

| Propiedad | Tipo | Rango / formato | Valor predeterminado del lector | Descripción |
|---|---|---|---|---|
| `name` | string | Texto UTF-8 | `"Pista"` | Nombre mostrado en la interfaz. |
| `bank` | integer | 0–16383 | `0` | Número de banco de FluidSynth/SoundFont. |
| `preset` | integer | 0–127 | `0` | Programa MIDI de base cero dentro del banco. |
| `color` | string | `#RRGGBB` hexadecimal | `#6c9df5` | Color visual de la pista. Los proyectos v2 deben usar el formato hexadecimal; el lector heredado también puede interpretar nombres QColor. |
| `volume` | integer | 0–127 | `100` | Control MIDI CC 7 de la pista. |
| `pan` | integer | 0–127 | `64` | Control MIDI CC 10: 0 izquierda, 64 centro, 127 derecha. |
| `reverbSend` | integer | 0–127 | `75` | Envío MIDI CC 91 a la reverb global. |
| `chorusSend` | integer | 0–127 | `35` | Envío MIDI CC 93 al chorus global. |
| `muted` | boolean | `true` / `false` | `false` | Silencia la pista completa. |
| `solo` | boolean | `true` / `false` | `false` | Si alguna pista está en solo, solo se oyen las pistas con `solo: true` que no estén silenciadas. |
| `notes` | array | Lista de objetos de nota | `[]` | Notas de la pista. |

Todos los valores de mezcla están limitados a sus rangos. En proyectos nuevos deben escribirse valores explícitos en lugar de depender de los valores predeterminados.

### 4.2 `bank` y `preset`: selección del instrumento

El instrumento se selecciona con:

```json
{
  "bank": 0,
  "preset": 73
}
```

Esto selecciona el banco 0, programa MIDI 73 (Flute en la tabla General MIDI). El índice de programa es **de base cero**:

- `preset: 0` = primer programa de la tabla GM, Acoustic Grand Piano.
- `preset: 1` = Bright Acoustic Piano.
- `preset: 73` = Flute.
- `preset: 127` = Gunshot.

No sumes ni restes uno al número de programa que recibe FluidSynth. La interfaz puede mostrar otros formatos de numeración, pero el archivo utiliza el número de programa MIDI de base cero.

El banco y el programa deben existir en el SoundFont indicado. Los SoundFonts GM como FluidR3 GM y TimGM6mb suelen organizar sus instrumentos principales en el banco 0, aunque un SoundFont personalizado puede utilizar otros bancos. Si el SoundFont no contiene la combinación solicitada, LCMS conserva el banco y el programa escritos en el proyecto, muestra el instrumento como no disponible y avisa al cargar el proyecto o el SoundFont. Esa pista no producirá sonido hasta cargar un SoundFont que contenga la combinación; **LCMS no debe sustituirla silenciosamente por piano ni por el primer preset disponible**.

#### Tabla de programas General MIDI (banco GM 0)

| `preset` | Instrumento | `preset` | Instrumento |
|---:|---|---:|---|
| 0 | Acoustic Grand Piano | 64 | Soprano Sax |
| 1 | Bright Acoustic Piano | 65 | Alto Sax |
| 2 | Electric Grand Piano | 66 | Tenor Sax |
| 3 | Honky-tonk Piano | 67 | Baritone Sax |
| 4 | Electric Piano 1 | 68 | Oboe |
| 5 | Electric Piano 2 | 69 | English Horn |
| 6 | Harpsichord | 70 | Bassoon |
| 7 | Clavinet | 71 | Clarinet |
| 8 | Celesta | 72 | Piccolo |
| 9 | Glockenspiel | 73 | Flute |
| 10 | Music Box | 74 | Recorder |
| 11 | Vibraphone | 75 | Pan Flute |
| 12 | Marimba | 76 | Blown Bottle |
| 13 | Xylophone | 77 | Shakuhachi |
| 14 | Tubular Bells | 78 | Whistle |
| 15 | Dulcimer | 79 | Ocarina |
| 16 | Drawbar Organ | 80 | Lead 1 (square) |
| 17 | Percussive Organ | 81 | Lead 2 (sawtooth) |
| 18 | Rock Organ | 82 | Lead 3 (calliope) |
| 19 | Church Organ | 83 | Lead 4 (chiff) |
| 20 | Reed Organ | 84 | Lead 5 (charang) |
| 21 | Accordion | 85 | Lead 6 (voice) |
| 22 | Harmonica | 86 | Lead 7 (fifths) |
| 23 | Tango Accordion | 87 | Lead 8 (bass + lead) |
| 24 | Acoustic Guitar (nylon) | 88 | Pad 1 (new age) |
| 25 | Acoustic Guitar (steel) | 89 | Pad 2 (warm) |
| 26 | Electric Guitar (jazz) | 90 | Pad 3 (polysynth) |
| 27 | Electric Guitar (clean) | 91 | Pad 4 (choir) |
| 28 | Electric Guitar (muted) | 92 | Pad 5 (bowed) |
| 29 | Overdriven Guitar | 93 | Pad 6 (metallic) |
| 30 | Distortion Guitar | 94 | Pad 7 (halo) |
| 31 | Guitar harmonics | 95 | Pad 8 (sweep) |
| 32 | Acoustic Bass | 96 | FX 1 (rain) |
| 33 | Electric Bass (finger) | 97 | FX 2 (soundtrack) |
| 34 | Electric Bass (pick) | 98 | FX 3 (crystal) |
| 35 | Fretless Bass | 99 | FX 4 (atmosphere) |
| 36 | Slap Bass 1 | 100 | FX 5 (brightness) |
| 37 | Slap Bass 2 | 101 | FX 6 (goblins) |
| 38 | Synth Bass 1 | 102 | FX 7 (echoes) |
| 39 | Synth Bass 2 | 103 | FX 8 (sci-fi) |
| 40 | Violin | 104 | Sitar |
| 41 | Viola | 105 | Banjo |
| 42 | Cello | 106 | Shamisen |
| 43 | Contrabass | 107 | Koto |
| 44 | Tremolo Strings | 108 | Kalimba |
| 45 | Pizzicato Strings | 109 | Bag Pipe |
| 46 | Orchestral Harp | 110 | Fiddle |
| 47 | Timpani | 111 | Shanai |
| 48 | String Ensemble 1 | 112 | Tinkle Bell |
| 49 | String Ensemble 2 | 113 | Agogo |
| 50 | SynthStrings 1 | 114 | Steel Drums |
| 51 | SynthStrings 2 | 115 | Woodblock |
| 52 | Choir Aahs | 116 | Taiko Drum |
| 53 | Voice Oohs | 117 | Melodic Tom |
| 54 | Synth Voice | 118 | Synth Drum |
| 55 | Orchestra Hit | 119 | Reverse Cymbal |
| 56 | Trumpet | 120 | Guitar Fret Noise |
| 57 | Trombone | 121 | Breath Noise |
| 58 | Tuba | 122 | Seashore |
| 59 | Muted Trumpet | 123 | Bird Tweet |
| 60 | French Horn | 124 | Telephone Ring |
| 61 | Brass Section | 125 | Helicopter |
| 62 | SynthBrass 1 | 126 | Applause |
| 63 | SynthBrass 2 | 127 | Gunshot |

Los nombres de esta tabla son las etiquetas estándar GM. El nombre, timbre y calidad audibles dependen del SoundFont real.

### 4.3 Compatibilidad con el campo `program`

Algunos proyectos creados por herramientas externas utilizan:

```json
{
  "bank": 0,
  "program": 73
}
```

El lector LCMS acepta `program` como alias de `preset` para facilitar esa compatibilidad. Si aparecen ambos campos, `preset` tiene prioridad. **Los proyectos nuevos deben escribir `preset`, no `program`**, porque `preset` es el nombre canónico del formato.

La versión anterior del lector solo reconocía `preset`; por eso un proyecto que tuviera únicamente `program` podía cargar todas las pistas como programa 0 (piano). El lector actualizado de esta especificación reconoce ambas formas.

### 4.4 Canales MIDI usados por las pistas

LCMS admite 15 pistas y reserva el canal MIDI 10 (índice interno 9) para probar instrumentos desde el explorador. La asignación es:

- Pistas 1–9: canales MIDI 1–9.
- Pistas 10–15: canales MIDI 11–16.
- El canal MIDI 10 no se asigna a pistas del proyecto.

Esto significa que las pistas de proyecto están pensadas para instrumentos melódicos/polifónicos. No se debe asumir que una pista en LCMS funciona como una pista estándar de batería General MIDI en el canal 10.

## 5. Notas (`tracks[].notes`)

Cada nota es un objeto con estos campos:

| Propiedad | Tipo | Rango | Predeterminado del lector | Significado |
|---|---|---:|---:|---|
| `pitch` | integer | 0–127 | `60` | Altura MIDI. |
| `start` | number | 0–4096 | `0.0` | Posición de inicio en pulsos de negra. |
| `length` | number | 0.0625–256 | `1.0` | Duración en pulsos de negra. |
| `velocity` | integer | 1–127 | `100` | Intensidad MIDI de Note On. |
| `muted` | boolean | `true` / `false` | `false` | Silencia únicamente esta nota. |

Ejemplo:

```json
{
  "pitch": 73,
  "start": 4.5,
  "length": 0.5,
  "velocity": 92,
  "muted": false
}
```

### 5.1 Unidades rítmicas

`start` y `length` **no son segundos, milisegundos, ticks MIDI ni números de compás**. Son pulsos de negra (*beats*):

| Valor | Duración |
|---:|---|
| `4.0` | 4 negras = un compás completo de 4/4 |
| `2.0` | 2 negras = blanca |
| `1.0` | 1 negra |
| `0.5` | 1 corchea |
| `0.25` | 1 semicorchea |
| `0.125` | 1 fusa |
| `0.0625` | 1/64 de negra, la duración mínima aceptada |

Los compases son de 4/4 en esta versión. El inicio de un compás `n` (numeración humana desde 1) es:

```text
start = (n - 1) * 4
```

Ejemplos:

- Tiempo 1 del compás 1: `start = 0.0`.
- Tiempo 3 del compás 1: `start = 2.0`.
- Tiempo 1 del compás 2: `start = 4.0`.
- Tiempo 1 y medio del compás 3: `start = 9.5`.

La duración en segundos se calcula así:

```text
segundos = beats * 60 / bpm
```

### 5.2 Alturas MIDI

`pitch` es un entero MIDI absoluto, no una cadena como `C4`, `Do4` o `F#5`.

| Nota | Número MIDI |
|---|---:|
| C1 / Do1 | 24 |
| C2 / Do2 | 36 |
| C3 / Do3 | 48 |
| C4 / Do4 | 60 |
| C5 / Do5 | 72 |
| C6 / Do6 | 84 |
| A4 / La4 (nota de afinación) | 69 |

La aplicación admite el rango MIDI completo 0–127. El piano roll puede requerir desplazamiento vertical para alcanzar registros muy graves o muy agudos.

### 5.3 Reglas de integridad de notas

- `pitch` debe ser un entero entre 0 y 127.
- `start` debe ser un número no negativo y `length` estrictamente positivo.
- El final de una nota es `start + length`; `length` no es el final.
- No deben existir notas con el mismo `pitch` y tiempos solapados dentro de la misma pista.
- `start` no debe superar 4096 beats y `length` no debe superar 256 beats.
- Para acordes, se crea una nota por cada altura, con el mismo `start` y `length` cuando deban sonar juntas.
- El nombre de la pista no selecciona el instrumento; la selección depende exclusivamente de `bank` y `preset`.
- Las notas deben respetar los rangos numéricos indicados; el lector no corrige valores fuera de rango en proyectos v2 estrictos.

## 6. Efectos globales (`effects`)

`effects` es un objeto con los parámetros de los efectos integrados de FluidSynth.

| Propiedad | Tipo | Rango | Predeterminado | Descripción |
|---|---|---:|---:|---|
| `reverbEnabled` | boolean | — | `true` | Activa la reverb global. |
| `reverbRoom` | number | 0.0–1.0 | `0.65` | Tamaño/ambiente de sala. |
| `reverbDamping` | number | 0.0–1.0 | `0.35` | Amortiguación de altas frecuencias. |
| `reverbWidth` | number | 0–100 | `100.0` | Anchura estéreo. |
| `reverbLevel` | number | 0.0–1.0 | `0.42` | Nivel de reverb. |
| `chorusEnabled` | boolean | — | `true` | Activa el chorus global. |
| `chorusVoices` | integer | 0–8 | `3` | Número de voces del chorus. |
| `chorusLevel` | number | 0.0–10.0 | `0.35` | Nivel del chorus según la escala de FluidSynth. |
| `chorusSpeed` | number | 0.1–5.0 | `0.25` | Velocidad del chorus. |
| `chorusDepth` | number | 0–21 | `7.0` | Profundidad del chorus. |

Ejemplo:

```json
{
  "effects": {
    "reverbEnabled": true,
    "reverbRoom": 0.65,
    "reverbDamping": 0.35,
    "reverbWidth": 100.0,
    "reverbLevel": 0.42,
    "chorusEnabled": true,
    "chorusVoices": 3,
    "chorusLevel": 0.35,
    "chorusSpeed": 0.25,
    "chorusDepth": 7.0
  }
}
```

Los envíos `reverbSend` y `chorusSend` de cada pista determinan cuánto participa esa pista en los efectos globales. Activar un efecto global no implica que todas las pistas tengan que usar el mismo envío. El formato y el control gráfico de LCMS admiten `chorusLevel` hasta `10.0`, según el rango de FluidSynth.

## 7. Nombres de compás (`barNames`)

`barNames` es una lista de objetos. `bar` usa un índice de base cero: `0` es el primer compás, `1` el segundo, etc. El rango admitido es 0–1 000 000.

```json
{
  "barNames": [
    { "bar": 0, "name": "Introducción" },
    { "bar": 4, "name": "Clímax" },
    { "bar": 8, "name": "Desenlace" }
  ]
}
```

Los nombres solo aparecen en la regla visual del piano roll. No crean compases, no mueven notas y no cambian la duración de la canción. Para un proyecto sin etiquetas, utiliza `"barNames": []`.

## 8. Duración y organización temporal del proyecto

LCMS calcula la duración musical a partir de la nota que termina más tarde:

```text
fin = max(note.start + note.length)
```

La línea de tiempo tiene una duración mínima de 16 beats (4 compases) y se amplía hasta el siguiente límite de compás de 4 beats. La exportación de audio utiliza esa longitud y añade la cola configurada para que los efectos puedan apagarse.

`loop` solo determina si la reproducción en directo vuelve al compás inicial cuando alcanza el final. No cambia `start`, `length` ni el número de notas. La exportación de audio renderiza una sola pasada, aunque `loop` sea `true`. El exportador MIDI conserva tempo, bancos, programas, controles de mezcla y eventos de notas; no guarda los SoundFonts ni el audio sintetizado.

## 9. Ejemplo completo y válido de `.lcms`

Este ejemplo contiene piano, bajo y flauta, todos con banco 0 y programas GM de base cero. Las rutas del SoundFont están vacías deliberadamente para que no apunten a un archivo que quizá no exista en el equipo de destino.

Guárdalo como `Ejemplo.lcms` en UTF-8:

```json
{
  "magic": "LCMS",
  "format": "LyndsCorpMusicStudioProject",
  "version": 2,
  "bpm": 96,
  "volume": 0.72,
  "loop": false,
  "soundfontRelative": "",
  "soundfontAbsolute": "",
  "effects": {
    "reverbEnabled": true,
    "reverbRoom": 0.65,
    "reverbDamping": 0.35,
    "reverbWidth": 100.0,
    "reverbLevel": 0.42,
    "chorusEnabled": true,
    "chorusVoices": 3,
    "chorusLevel": 0.35,
    "chorusSpeed": 0.25,
    "chorusDepth": 7.0
  },
  "tracks": [
    {
      "name": "Piano · armonía",
      "bank": 0,
      "preset": 0,
      "color": "#6c9df5",
      "volume": 92,
      "pan": 58,
      "reverbSend": 62,
      "chorusSend": 18,
      "muted": false,
      "solo": false,
      "notes": [
        { "pitch": 60, "start": 0.0, "length": 3.75, "velocity": 76, "muted": false },
        { "pitch": 64, "start": 0.0, "length": 3.75, "velocity": 70, "muted": false },
        { "pitch": 67, "start": 0.0, "length": 3.75, "velocity": 72, "muted": false },
        { "pitch": 57, "start": 4.0, "length": 3.75, "velocity": 74, "muted": false },
        { "pitch": 60, "start": 4.0, "length": 3.75, "velocity": 68, "muted": false },
        { "pitch": 64, "start": 4.0, "length": 3.75, "velocity": 71, "muted": false },
        { "pitch": 53, "start": 8.0, "length": 3.75, "velocity": 75, "muted": false },
        { "pitch": 57, "start": 8.0, "length": 3.75, "velocity": 68, "muted": false },
        { "pitch": 60, "start": 8.0, "length": 3.75, "velocity": 71, "muted": false },
        { "pitch": 55, "start": 12.0, "length": 3.75, "velocity": 77, "muted": false },
        { "pitch": 59, "start": 12.0, "length": 3.75, "velocity": 69, "muted": false },
        { "pitch": 62, "start": 12.0, "length": 3.75, "velocity": 72, "muted": false }
      ]
    },
    {
      "name": "Bajo · fundamentales",
      "bank": 0,
      "preset": 32,
      "color": "#55c6a9",
      "volume": 105,
      "pan": 64,
      "reverbSend": 12,
      "chorusSend": 0,
      "muted": false,
      "solo": false,
      "notes": [
        { "pitch": 36, "start": 0.0, "length": 3.5, "velocity": 84, "muted": false },
        { "pitch": 33, "start": 4.0, "length": 3.5, "velocity": 82, "muted": false },
        { "pitch": 29, "start": 8.0, "length": 3.5, "velocity": 84, "muted": false },
        { "pitch": 31, "start": 12.0, "length": 3.5, "velocity": 86, "muted": false }
      ]
    },
    {
      "name": "Flauta · melodía",
      "bank": 0,
      "preset": 73,
      "color": "#e8a65b",
      "volume": 96,
      "pan": 70,
      "reverbSend": 48,
      "chorusSend": 12,
      "muted": false,
      "solo": false,
      "notes": [
        { "pitch": 72, "start": 0.0, "length": 0.75, "velocity": 78, "muted": false },
        { "pitch": 76, "start": 1.0, "length": 0.75, "velocity": 82, "muted": false },
        { "pitch": 79, "start": 2.0, "length": 1.5, "velocity": 88, "muted": false },
        { "pitch": 76, "start": 4.0, "length": 0.75, "velocity": 80, "muted": false },
        { "pitch": 72, "start": 5.0, "length": 0.75, "velocity": 76, "muted": false },
        { "pitch": 74, "start": 6.0, "length": 1.5, "velocity": 84, "muted": false },
        { "pitch": 67, "start": 8.0, "length": 0.75, "velocity": 80, "muted": false },
        { "pitch": 72, "start": 9.0, "length": 0.75, "velocity": 84, "muted": false },
        { "pitch": 76, "start": 10.0, "length": 1.5, "velocity": 90, "muted": false },
        { "pitch": 79, "start": 12.0, "length": 0.75, "velocity": 84, "muted": false },
        { "pitch": 81, "start": 13.0, "length": 0.75, "velocity": 90, "muted": false },
        { "pitch": 84, "start": 14.0, "length": 1.5, "velocity": 98, "muted": false }
      ]
    }
  ],
  "barNames": [
    { "bar": 0, "name": "Inicio" },
    { "bar": 2, "name": "Melodía" }
  ]
}
```

El ejemplo es estructuralmente válido. Para oír los instrumentos GM correctos, carga un SoundFont que contenga esos bancos y programas; con las rutas vacías el lector no puede localizar uno automáticamente.

## 10. Plantilla canónica del documento

La siguiente plantilla muestra la estructura mínima completa de un proyecto v2. Los valores pueden sustituirse, pero los nombres de las propiedades no deben cambiarse.

```json
{
  "magic": "LCMS",
  "format": "LyndsCorpMusicStudioProject",
  "version": 2,
  "bpm": 120,
  "volume": 0.72,
  "loop": false,
  "soundfontRelative": "",
  "soundfontAbsolute": "",
  "effects": {
    "reverbEnabled": true,
    "reverbRoom": 0.65,
    "reverbDamping": 0.35,
    "reverbWidth": 100.0,
    "reverbLevel": 0.42,
    "chorusEnabled": true,
    "chorusVoices": 3,
    "chorusLevel": 0.35,
    "chorusSpeed": 0.25,
    "chorusDepth": 7.0
  },
  "tracks": [
    {
      "name": "Nombre de pista",
      "bank": 0,
      "preset": 0,
      "color": "#6c9df5",
      "volume": 100,
      "pan": 64,
      "reverbSend": 75,
      "chorusSend": 35,
      "muted": false,
      "solo": false,
      "notes": [
        {
          "pitch": 60,
          "start": 0.0,
          "length": 1.0,
          "velocity": 100,
          "muted": false
        }
      ]
    }
  ],
  "barNames": []
}
```

### Conversión rápida de compás a beats

Para una pieza de 4/4, cada compás ocupa 4 beats. La posición del primer beat del compás humano `n` es `(n - 1) * 4`. Dentro de cada compás, los cuatro tiempos comienzan en offsets `0`, `1`, `2` y `3`. Una corchea ocupa `0.5` beats y una semicorchea `0.25` beats. Por ejemplo, la segunda corchea del tercer tiempo del compás 5 empieza en `start = 16.5` (`(5 - 1) * 4 + 2.5`).

## 11. Validación antes de entregar un proyecto

Antes de considerar terminado un `.lcms`, comprueba:

- [ ] El contenido se puede analizar como JSON UTF-8.
- [ ] `magic` y `format` coinciden exactamente con esta especificación y `version` es el entero `2`.
- [ ] `bpm` está entre 30 y 300 y `volume` entre 0.0 y 1.0.
- [ ] Hay entre 1 y 15 pistas.
- [ ] Cada pista tiene `name`, `bank`, `preset`, `color`, los cuatro controles de mezcla, `muted`, `solo` y `notes`.
- [ ] Cada `preset` es un entero de 0 a 127 y `bank` un entero de 0 a 16383.
- [ ] Cada pista contiene un array `notes`, aunque esté vacío.
- [ ] Cada nota tiene `pitch`, `start`, `length`, `velocity` y `muted`.
- [ ] `pitch` es un entero 0–127; `start` es 0–4096; `length` es 0.0625–256; `velocity` es 1–127.
- [ ] Los valores booleanos son `true` o `false`, no cadenas `"true"` o `"false"`.
- [ ] Los valores de `effects` están dentro de los rangos de la sección 6.
- [ ] `barNames` utiliza índices de compás de base cero.
- [ ] Las rutas de SoundFont son reales o están vacías; nunca son rutas inventadas.
- [ ] Cada combinación `bank` + `preset` existe en el SoundFont que se usará; si no se ha podido comprobar, se indica como requisito pendiente.

## 12. Compatibilidad y migración

- El lector actual acepta proyectos `LyndsCorpMusicStudioProject` v2.
- Si `version` falta en un proyecto `.lcms` antiguo, se interpreta como v2 heredado.
- Si `version` está presente y no es `2`, el lector devuelve un error de versión no compatible.
- `preset` es el campo canónico. `program` se acepta como alias de lectura cuando `preset` no existe; el escritor de LCMS guarda siempre `preset`.
- También se mantiene la lectura de proyectos antiguos con `format: "SonoraStudioProject"`, destinados a migración a `.lcms`.
- Los proyectos antiguos que no incluyan algunos controles de mezcla usan los valores predeterminados indicados en las tablas.
- Los proyectos v2 que incluyen `version: 2` se validan estrictamente: campos obligatorios, tipos y rangos incorrectos producen un error en lugar de una corrección silenciosa. Los proyectos heredados sin `version` conservan valores predeterminados y ajustes de compatibilidad; por ello los proyectos nuevos deben incluir siempre el esquema completo de v2.
- Si un banco o programa no existe en el SoundFont cargado, LCMS conserva los números originales y avisa; esa pista no sonará hasta cargar un SoundFont compatible. No se debe cambiar el instrumento automáticamente para hacer desaparecer el aviso.

## 13. Campos que NO forman parte del formato v2

No añadas estos campos esperando que LCMS los procese:

- `timeSignature`, `meter` o `beatsPerBar`: el editor trabaja en 4/4.
- `duration`, `songLength` o `end`: la duración se calcula a partir de las notas.
- `instrumentName`: los nombres se obtienen del SoundFont al consultar el programa.
- `trackType`, `midiChannel` o `channel`: LCMS asigna los canales automáticamente según el orden de las pistas.
- `automation`, `volumeAutomation`, `panAutomation`: la versión v2 no dispone de automatización.
- `audio`, `samples`, `soundfontData`: los sonidos y SoundFonts no se incrustan en el proyecto.

No confundas campos internos de FluidSynth, mensajes MIDI exportados o propiedades de otros secuenciadores con propiedades válidas de `.lcms`.

---

**Resumen técnico:** un proyecto `.lcms` válido es JSON UTF-8 con la estructura canónica de la sección 10, usa `preset` (no `program`) con índices GM de base cero, expresa posiciones y duraciones en beats y no inventa rutas de SoundFont. Un archivo que respeta esta especificación se puede abrir como proyecto LCMS; la reproducción con los timbres esperados requiere además un SoundFont que contenga los bancos y programas indicados.
