#include "audio/audio_engine.h"

#include "audio/fluid_synth_config.h"

#include <QAudio>
#include <QAudioDevice>
#include <QFile>
#include <QIODevice>
#include <QMediaDevices>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace lcms {

// Pulls synthesized audio from FluidSynth and converts it to the device's sample format.
class OutputDevice final : public QIODevice {
public:
    OutputDevice(fluid_synth_t *synth, const QAudioFormat &format)
        : m_synth(synth), m_format(format)
    {
        open(QIODevice::ReadOnly);
    }

    bool isSequential() const override { return true; }

protected:
    qint64 readData(char *data, qint64 maxSize) override
    {
        const int channels = m_format.channelCount();
        const int bytesPerSample = m_format.bytesPerSample();
        const int bytesPerFrame = channels * bytesPerSample;
        if (!m_synth || !data || maxSize <= 0 || bytesPerFrame <= 0)
            return 0;

        qint64 available = m_pending.size() - m_offset;
        while (available < maxSize) {
            const qint64 missing = maxSize - available;
            const int frames = static_cast<int>(std::min<qint64>((missing + bytesPerFrame - 1) / bytesPerFrame, 8192));
            std::vector<float> left(static_cast<std::size_t>(frames));
            std::vector<float> right(static_cast<std::size_t>(frames));
            if (fluid_synth_write_float(m_synth, frames, left.data(), 0, 1, right.data(), 0, 1) != FLUID_OK)
                return -1;

            QByteArray block(frames * bytesPerFrame, Qt::Uninitialized);
            char *dst = block.data();
            for (int f = 0; f < frames; ++f) {
                const float l = std::clamp(left[static_cast<std::size_t>(f)], -1.0F, 1.0F);
                const float r = std::clamp(right[static_cast<std::size_t>(f)], -1.0F, 1.0F);
                for (int c = 0; c < channels; ++c) {
                    float s = 0.0F;
                    if (channels == 1) s = (l + r) * 0.5F;
                    else if (c == 0) s = l;
                    else if (c == 1) s = r;
                    writeSample(dst, s);
                    dst += bytesPerSample;
                }
            }
            m_pending.append(block);
            available += block.size();
        }

        const qint64 count = std::min(maxSize, available);
        std::memcpy(data, m_pending.constData() + m_offset, static_cast<std::size_t>(count));
        m_offset += count;
        if (m_offset >= m_pending.size()) {
            m_pending.clear();
            m_offset = 0;
        }
        return count;
    }

    qint64 writeData(const char *, qint64) override { return -1; }

private:
    void writeSample(char *dst, float s) const
    {
        switch (m_format.sampleFormat()) {
        case QAudioFormat::UInt8: {
            const auto v = static_cast<quint8>(std::lround((s * 0.5F + 0.5F) * 255.0F));
            std::memcpy(dst, &v, 1);
            break;
        }
        case QAudioFormat::Int16: {
            const auto v = static_cast<qint16>(std::lround(s * 32767.0F));
            std::memcpy(dst, &v, 2);
            break;
        }
        case QAudioFormat::Int32: {
            const auto v = static_cast<qint32>(std::llround(static_cast<double>(s) * 2147483647.0));
            std::memcpy(dst, &v, 4);
            break;
        }
        case QAudioFormat::Float:
            std::memcpy(dst, &s, 4);
            break;
        default:
            break;
        }
    }

    fluid_synth_t *m_synth;
    QAudioFormat m_format;
    QByteArray m_pending;
    qint64 m_offset = 0;
};

AudioEngine::AudioEngine()
{
    const QAudioDevice output = QMediaDevices::defaultAudioOutput();
    QAudioFormat format;
    if (output.isNull()) {
        m_outputError = QStringLiteral("Qt no encuentra la salida de audio predeterminada. "
                                       "Comprueba que PipeWire o PulseAudio esté en marcha.");
    } else {
        format = output.preferredFormat();
        m_outputName = output.description();
        // FluidSynth's output adapter intentionally handles mono and stereo only.
        // Do not silently fill just two channels when the device prefers surround.
        if (format.channelCount() != 1 && format.channelCount() != 2) {
            QAudioFormat stereo = format;
            stereo.setChannelCount(2);
            if (output.isFormatSupported(stereo)) {
                format = stereo;
            } else {
                QAudioFormat mono = format;
                mono.setChannelCount(1);
                if (output.isFormatSupported(mono))
                    format = mono;
            }
        }
        if (format.sampleRate() <= 0 || (format.channelCount() != 1 && format.channelCount() != 2) ||
            format.sampleFormat() == QAudioFormat::Unknown || !output.isFormatSupported(format)) {
            m_outputError = QStringLiteral("La salida de audio no ofrece un formato mono o estéreo compatible.");
        } else {
            m_sampleRate = format.sampleRate();
        }
    }

    m_settings = new_fluid_settings();
    if (!m_settings)
        return;
    if (!configureSynthSettings(m_settings, static_cast<double>(m_sampleRate), 0.72)) {
        m_outputError = QStringLiteral("No se pudo configurar FluidSynth.");
        return;
    }
    m_synth = new_fluid_synth(m_settings);
    if (!m_synth)
        return;

    if (!m_outputError.isEmpty())
        return;

    m_source = std::make_unique<OutputDevice>(m_synth, format);
    m_sink = std::make_unique<QAudioSink>(output, format);
    m_sink->setBufferSize(m_sampleRate * format.bytesPerFrame() / 4);
    m_sink->start(m_source.get());
    if (m_sink->error() != QAudio::NoError) {
        m_outputError = QStringLiteral("Qt no pudo abrir «%1». Revisa Preferencias del sistema Sonido.")
                            .arg(m_outputName);
        m_sink->stop();
        m_sink.reset();
        m_source.reset();
    } else {
        m_outputReady = true;
    }
}

AudioEngine::~AudioEngine()
{
    if (m_sink)
        m_sink->stop();
    m_sink.reset();
    m_source.reset();
    if (m_synth)
        delete_fluid_synth(m_synth);
    if (m_settings)
        delete_fluid_settings(m_settings);
}

bool AudioEngine::loadSoundFont(const QString &path, QString *error)
{
    if (!m_synth) {
        if (error) *error = QStringLiteral("No se pudo iniciar FluidSynth.");
        return false;
    }
    const QByteArray encoded = QFile::encodeName(path);
    const int id = fluid_synth_sfload(m_synth, encoded.constData(), 1);
    if (id == FLUID_FAILED) {
        if (error) *error = QStringLiteral("FluidSynth no pudo abrir ese SoundFont.");
        return false;
    }
    allSoundsOff();
    if (m_soundFontId >= 0 && m_soundFontId != id)
        fluid_synth_sfunload(m_synth, m_soundFontId, 1);
    m_soundFontId = id;
    return true;
}

void AudioEngine::unloadSoundFont()
{
    if (!m_synth || m_soundFontId < 0)
        return;
    allSoundsOff();
    fluid_synth_sfunload(m_synth, m_soundFontId, 1);
    m_soundFontId = -1;
}

std::vector<PresetInfo> AudioEngine::presets() const
{
    std::vector<PresetInfo> result;
    if (!m_synth || m_soundFontId < 0)
        return result;
    fluid_sfont_t *font = fluid_synth_get_sfont_by_id(m_synth, m_soundFontId);
    if (!font)
        return result;

    fluid_sfont_iteration_start(font);
    while (fluid_preset_t *preset = fluid_sfont_iteration_next(font)) {
        const char *name = fluid_preset_get_name(preset);
        result.push_back({QString::fromUtf8(name ? name : "Instrumento"),
                          fluid_preset_get_banknum(preset), fluid_preset_get_num(preset)});
    }
    std::sort(result.begin(), result.end(), [](const PresetInfo &a, const PresetInfo &b) {
        return a.bank != b.bank ? a.bank < b.bank : a.preset < b.preset;
    });
    return result;
}

void AudioEngine::selectProgram(int channel, int bank, int preset)
{
    if (m_synth && m_soundFontId >= 0)
        fluid_synth_program_select(m_synth, channel, m_soundFontId, bank, preset);
}

bool AudioEngine::applyTrack(int channel, const Track &track, bool audible)
{
    if (!m_synth || m_soundFontId < 0)
        return false;
    return applySynthTrack(m_synth, m_soundFontId, channel, track, audible);
}

void AudioEngine::applyTrackSettings(int channel, const Track &track, bool audible)
{
    if (!m_synth)
        return;
    fluid_synth_cc(m_synth, channel, 7, audible ? track.volume : 0);
    fluid_synth_cc(m_synth, channel, 10, track.pan);
    fluid_synth_cc(m_synth, channel, 91, track.reverbSend);
    fluid_synth_cc(m_synth, channel, 93, track.chorusSend);
}

void AudioEngine::applyEffects(const Effects &effects)
{
    applySynthEffects(m_synth, effects);
}

void AudioEngine::setGain(float gain)
{
    if (m_synth)
        fluid_synth_set_gain(m_synth, gain);
}

void AudioEngine::noteOn(int channel, int pitch, int velocity)
{
    if (m_synth)
        fluid_synth_noteon(m_synth, channel, pitch, velocity);
}

void AudioEngine::noteOff(int channel, int pitch)
{
    if (m_synth)
        fluid_synth_noteoff(m_synth, channel, pitch);
}

void AudioEngine::allSoundsOff(int channel)
{
    if (m_synth)
        fluid_synth_all_sounds_off(m_synth, channel);
}

void AudioEngine::allSoundsOff()
{
    for (int channel = 0; channel < 16; ++channel)
        allSoundsOff(channel);
}

}  // namespace lcms
