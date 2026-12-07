#pragma once

#include "model/song.h"

#include <QAudioSink>
#include <QString>

#include <fluidsynth.h>

#include <memory>
#include <vector>

namespace lcms {

class OutputDevice;

// Owns the FluidSynth synth and the system audio output. Knows nothing about songs or the UI.
class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();
    AudioEngine(const AudioEngine &) = delete;
    AudioEngine &operator=(const AudioEngine &) = delete;

    bool synthReady() const { return m_synth != nullptr; }
    bool outputReady() const { return m_outputReady; }
    QString outputError() const { return m_outputError; }
    QString outputName() const { return m_outputName; }
    bool hasSoundFont() const { return m_soundFontId >= 0; }

    bool loadSoundFont(const QString &path, QString *error);
    void unloadSoundFont();
    std::vector<PresetInfo> presets() const;

    void selectProgram(int channel, int bank, int preset);
    void applyTrack(int channel, const Track &track, bool audible);
    void applyTrackSettings(int channel, const Track &track, bool audible);
    void applyEffects(const Effects &effects);
    void setGain(float gain);

    void noteOn(int channel, int pitch, int velocity);
    void noteOff(int channel, int pitch);
    void allSoundsOff(int channel);
    void allSoundsOff();

private:
    fluid_settings_t *m_settings = nullptr;
    fluid_synth_t *m_synth = nullptr;
    std::unique_ptr<OutputDevice> m_source;
    std::unique_ptr<QAudioSink> m_sink;
    int m_soundFontId = -1;
    int m_sampleRate = 44100;
    bool m_outputReady = false;
    QString m_outputName;
    QString m_outputError;
};

}  // namespace lcms
