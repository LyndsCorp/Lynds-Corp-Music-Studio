# Historial de cambios

## 1.1.0 — Lynds Corp Music Studio

- Renombrado a **Lynds Corp Music Studio** y nueva extensión de proyecto `.lcms`.
- Persistencia de la última sesión, el proyecto y la ruta del SoundFont.
- Resolución de SoundFont por ruta relativa y absoluta dentro de cada proyecto.
- Explorador de presets con búsqueda y teclado virtual de prueba.
- Mezclador con volumen, panorama, silencio y solo por pista.
- Envíos de reverb y chorus independientes por pista.
- Controles globales de reverb y chorus.
- Piano roll ampliado a Do2–Do7, con velocidad MIDI, duplicación y cuantización de notas.
- Exportación WAV y MIDI tipo 1.
- Lectura compatible con proyectos `.sonora` de la primera versión.


## 1.2.0 — Salida de audio integrada con KDE

- Eliminado el controlador de audio propio de FluidSynth (`new_fluid_audio_driver`), que podía intentar abrir ALSA directamente y fallar aunque el escritorio tuviera audio.
- El audio sintetizado ahora se envía mediante `QAudioSink` al dispositivo predeterminado que KDE/Qt Multimedia anuncia.
- Qt Multimedia negocia el formato de salida del dispositivo (frecuencia, canales y formato de muestra); FluidSynth genera el audio en ese formato.
- Añadida la dependencia `Qt6::Multimedia` y el paquete `qt6-multimedia-dev`.
- Los mensajes de error ahora identifican la salida predeterminada de KDE/Qt y no culpan a FluidSynth de abrir el dispositivo.
