# Formato de proyecto `.lcms`

Los proyectos de Lynds Corp Music Studio usan JSON en UTF-8. La extensión `.lcms` identifica el formato; el contenido está pensado para ser legible y fácil de respaldar.

## Cabecera

```json
{
  "magic": "LCMS",
  "format": "LyndsCorpMusicStudioProject",
  "version": 2
}
```

`magic` y `format` permiten reconocer el tipo de archivo. `version` permite evolucionar el proyecto sin confundirlo con versiones anteriores.

## SoundFont

- `soundfontRelative`: ruta relativa desde la carpeta del proyecto, preferida para proyectos que se mueven junto a su SoundFont.
- `soundfontAbsolute`: ruta absoluta de respaldo para encontrar el archivo cuando no está junto al proyecto.

El SoundFont no se incrusta dentro del `.lcms`. Si las dos rutas dejan de ser válidas, la aplicación pide localizar el `.sf2` o `.sf3`.

## Canción y efectos

La canción guarda `bpm`, `volume` y `loop`. El objeto `effects` almacena la configuración global de reverb y chorus.

## Pistas y notas

Cada elemento de `tracks` guarda el nombre, color, banco y preset del SoundFont, volumen, panorama, envíos de efectos, silencio/solo y una lista `notes`.

Cada nota contiene:

- `pitch`: número de nota MIDI (Do2–Do7 en el editor).
- `start`: posición de inicio en pulsos de negra.
- `length`: duración en pulsos de negra.
- `velocity`: velocidad MIDI, de 1 a 127.

Los proyectos de la primera versión (`SonoraStudioProject`, extensión `.sonora`) se pueden abrir para migrarlos manualmente guardándolos como `.lcms`.
