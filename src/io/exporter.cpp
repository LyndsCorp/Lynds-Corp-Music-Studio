#include "io/exporter.h"

#include <QFile>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <fluidsynth.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace lcms {

namespace {

constexpr int kRate = 44100;

struct SynthHandle {
    fluid_settings_t *settings = nullptr;
    fluid_synth_t *synth = nullptr;
    ~SynthHandle()
    {
        if (synth) delete_fluid_synth(synth);
        if (settings) delete_fluid_settings(settings);
    }
};

struct RenderEvent {
    std::int64_t frame;
    bool on;
    int channel;
    int pitch;
    int velocity;
};

void appendLe16(QByteArray &out, quint16 v)
{
    out.append(static_cast<char>(v & 0xffU));
    out.append(static_cast<char>((v >> 8U) & 0xffU));
}

void appendLe32(QByteArray &out, quint32 v)
{
    for (int i = 0; i < 4; ++i)
        out.append(static_cast<char>((v >> (8 * i)) & 0xffU));
}

void appendBe16(QByteArray &out, quint16 v)
{
    out.append(static_cast<char>((v >> 8U) & 0xffU));
    out.append(static_cast<char>(v & 0xffU));
}

void appendBe32(QByteArray &out, quint32 v)
{
    for (int i = 3; i >= 0; --i)
        out.append(static_cast<char>((v >> (8 * i)) & 0xffU));
}

void appendVarLen(QByteArray &out, quint32 value)
{
    quint32 buffer = value & 0x7fU;
    while ((value >>= 7U) != 0U) {
        buffer <<= 8U;
        buffer |= ((value & 0x7fU) | 0x80U);
    }
    while (true) {
        out.append(static_cast<char>(buffer & 0xffU));
        if ((buffer & 0x80U) != 0U) buffer >>= 8U;
        else break;
    }
}

void appendSample(QByteArray &out, float sample, WavDepth depth)
{
    const float s = std::clamp(sample, -1.0F, 1.0F);
    switch (depth) {
    case WavDepth::Pcm16:
        appendLe16(out, static_cast<quint16>(static_cast<qint16>(std::lrint(s * 32767.0F))));
        break;
    case WavDepth::Pcm24: {
        const auto v = static_cast<std::int32_t>(std::lrint(static_cast<double>(s) * 8388607.0));
        out.append(static_cast<char>(v & 0xff));
        out.append(static_cast<char>((v >> 8) & 0xff));
        out.append(static_cast<char>((v >> 16) & 0xff));
        break;
    }
    case WavDepth::Float32: {
        quint32 raw = 0;
        std::memcpy(&raw, &s, sizeof(raw));
        appendLe32(out, raw);
        break;
    }
    }
}

QByteArray metaEvent(quint8 type, const QByteArray &payload)
{
    QByteArray out;
    out.append(static_cast<char>(0xff));
    out.append(static_cast<char>(type));
    appendVarLen(out, static_cast<quint32>(payload.size()));
    out.append(payload);
    return out;
}

struct MidiEvent {
    quint32 tick;
    QByteArray bytes;
    int order;
};

}  // namespace

bool renderWav(const Song &song, const QString &soundFontPath, const QString &path,
               WavDepth depth, QString &error)
{
    SynthHandle h;
    h.settings = new_fluid_settings();
    if (!h.settings) {
        error = QStringLiteral("No se pudo crear FluidSynth.");
        return false;
    }
    fluid_settings_setnum(h.settings, "synth.sample-rate", kRate);
    fluid_settings_setnum(h.settings, "synth.gain", song.volume);
    fluid_settings_setint(h.settings, "synth.polyphony", 512);
    h.synth = new_fluid_synth(h.settings);
    if (!h.synth) {
        error = QStringLiteral("No se pudo crear el sintetizador.");
        return false;
    }
    const int sfid = fluid_synth_sfload(h.synth, QFile::encodeName(soundFontPath).constData(), 1);
    if (sfid == FLUID_FAILED) {
        error = QStringLiteral("FluidSynth no pudo abrir el SoundFont.");
        return false;
    }
    fluid_synth_set_reverb(h.synth, song.effects.reverbRoom, song.effects.reverbDamping,
                           song.effects.reverbWidth,
                           song.effects.reverbEnabled ? song.effects.reverbLevel : 0.0);
    fluid_synth_set_chorus(h.synth, song.effects.chorusVoices,
                           song.effects.chorusEnabled ? song.effects.chorusLevel : 0.0,
                           song.effects.chorusSpeed, song.effects.chorusDepth, FLUID_CHORUS_MOD_SINE);

    std::vector<RenderEvent> events;
    double endBeat = 16.0;
    for (std::size_t i = 0; i < song.tracks.size(); ++i) {
        const Track &track = song.tracks[i];
        const int channel = channelForTrack(i);
        fluid_synth_program_select(h.synth, channel, sfid, track.bank, track.preset);
        fluid_synth_cc(h.synth, channel, 7, trackAudible(song, i) ? track.volume : 0);
        fluid_synth_cc(h.synth, channel, 10, track.pan);
        fluid_synth_cc(h.synth, channel, 91, track.reverbSend);
        fluid_synth_cc(h.synth, channel, 93, track.chorusSend);
        for (const Note &note : track.notes) {
            if (!noteAudible(song, i, note))
                continue;
            const double perBeat = kRate * 60.0 / song.bpm;
            events.push_back({static_cast<std::int64_t>(std::llround(note.start * perBeat)), true,
                              channel, note.pitch, note.velocity});
            events.push_back({static_cast<std::int64_t>(std::llround((note.start + note.length) * perBeat)),
                              false, channel, note.pitch, 0});
            endBeat = std::max(endBeat, note.start + note.length);
        }
    }
    std::stable_sort(events.begin(), events.end(), [](const RenderEvent &a, const RenderEvent &b) {
        return a.frame != b.frame ? a.frame < b.frame : (!a.on && b.on);
    });

    const auto total = static_cast<std::int64_t>(std::llround((endBeat * 60.0 / song.bpm + 3.0) * kRate));
    QByteArray pcm;
    std::int64_t pos = 0;
    std::vector<float> left(512), right(512);
    auto renderUntil = [&](std::int64_t target) {
        while (pos < target) {
            const int n = static_cast<int>(std::min<std::int64_t>(512, target - pos));
            fluid_synth_write_float(h.synth, n, left.data(), 0, 1, right.data(), 0, 1);
            for (int i = 0; i < n; ++i) {
                appendSample(pcm, left[static_cast<std::size_t>(i)], depth);
                appendSample(pcm, right[static_cast<std::size_t>(i)], depth);
            }
            pos += n;
        }
    };
    for (const RenderEvent &e : events) {
        renderUntil(std::min(e.frame, total));
        if (e.on) fluid_synth_noteon(h.synth, e.channel, e.pitch, e.velocity);
        else fluid_synth_noteoff(h.synth, e.channel, e.pitch);
    }
    renderUntil(total);

    const bool isFloat = depth == WavDepth::Float32;
    const quint16 bits = depth == WavDepth::Pcm24 ? 24 : (isFloat ? 32 : 16);
    const quint16 align = static_cast<quint16>(2 * bits / 8);
    const auto dataBytes = static_cast<quint32>(pcm.size());
    QByteArray out;
    out.append("RIFF", 4);
    appendLe32(out, 36U + dataBytes);
    out.append("WAVEfmt ", 8);
    appendLe32(out, 16);
    appendLe16(out, isFloat ? 3 : 1);
    appendLe16(out, 2);
    appendLe32(out, kRate);
    appendLe32(out, static_cast<quint32>(kRate) * align);
    appendLe16(out, align);
    appendLe16(out, bits);
    out.append("data", 4);
    appendLe32(out, dataBytes);
    out.append(pcm);

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        error = file.errorString();
        return false;
    }
    if (file.write(out) != out.size() || !file.commit()) {
        error = file.errorString();
        return false;
    }
    return true;
}

bool exportCompressed(const Song &song, const QString &soundFontPath, const QString &path,
                      const QString &codec, QString &error)
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty()) {
        error = QStringLiteral("Falta FFmpeg. Instálalo con: sudo apt install ffmpeg");
        return false;
    }
    QTemporaryDir temp;
    if (!temp.isValid()) {
        error = QStringLiteral("No se pudo crear una carpeta temporal.");
        return false;
    }
    const QString wav = temp.filePath(QStringLiteral("render.wav"));
    if (!renderWav(song, soundFontPath, wav, WavDepth::Pcm16, error))
        return false;

    QStringList args = {QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
                        QStringLiteral("-y"), QStringLiteral("-i"), wav, QStringLiteral("-vn")};
    if (codec == QStringLiteral("flac"))
        args << QStringLiteral("-c:a") << QStringLiteral("flac");
    else if (codec == QStringLiteral("ogg"))
        args << QStringLiteral("-c:a") << QStringLiteral("libvorbis") << QStringLiteral("-q:a") << QStringLiteral("6");
    else
        args << QStringLiteral("-c:a") << QStringLiteral("libmp3lame") << QStringLiteral("-q:a") << QStringLiteral("2");
    args << path;

    QProcess process;
    process.start(ffmpeg, args);
    if (!process.waitForStarted() || !process.waitForFinished(-1) ||
        process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        error = QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
        if (error.isEmpty())
            error = process.errorString();
        return false;
    }
    return true;
}

bool exportMidi(const Song &song, const QString &path, QString &error)
{
    QByteArray midi;
    midi.append("MThd", 4);
    appendBe32(midi, 6);
    appendBe16(midi, 1);
    appendBe16(midi, static_cast<quint16>(song.tracks.size() + 1));
    appendBe16(midi, static_cast<quint16>(kTicksPerBeat));

    // Conductor track: tempo and time signature.
    QByteArray conductor;
    const auto micros = static_cast<quint32>(std::llround(60000000.0 / song.bpm));
    QByteArray tempo;
    tempo.append(static_cast<char>((micros >> 16U) & 0xffU));
    tempo.append(static_cast<char>((micros >> 8U) & 0xffU));
    tempo.append(static_cast<char>(micros & 0xffU));
    appendVarLen(conductor, 0);
    conductor.append(metaEvent(0x51, tempo));
    appendVarLen(conductor, 0);
    conductor.append(metaEvent(0x58, QByteArray::fromHex("04021808")));
    appendVarLen(conductor, 0);
    conductor.append(metaEvent(0x2f, QByteArray()));
    midi.append("MTrk", 4);
    appendBe32(midi, static_cast<quint32>(conductor.size()));
    midi.append(conductor);

    for (std::size_t i = 0; i < song.tracks.size(); ++i) {
        const Track &track = song.tracks[i];
        const int channel = channelForTrack(i);
        const int bank = track.bank;
        const int volume = trackAudible(song, i) ? track.volume : 0;
        auto msg = [](int status, int a, int b) {
            QByteArray m;
            m.append(static_cast<char>(status));
            m.append(static_cast<char>(a));
            m.append(static_cast<char>(b));
            return m;
        };
        std::vector<MidiEvent> events = {
            {0, msg(0xb0 | channel, 0, (bank >> 7) & 0x7f), 0},
            {0, msg(0xb0 | channel, 32, bank & 0x7f), 0},
            {0, msg(0xc0 | channel, track.preset & 0x7f, 0), 1},
            {0, msg(0xb0 | channel, 7, volume), 1},
            {0, msg(0xb0 | channel, 10, track.pan), 1},
            {0, msg(0xb0 | channel, 91, track.reverbSend), 1},
            {0, msg(0xb0 | channel, 93, track.chorusSend), 1},
        };
        for (const Note &note : track.notes) {
            if (!noteAudible(song, i, note))
                continue;
            const auto on = static_cast<quint32>(std::llround(note.start * kTicksPerBeat));
            const auto off = static_cast<quint32>(std::llround((note.start + note.length) * kTicksPerBeat));
            events.push_back({on, msg(0x90 | channel, note.pitch, note.velocity), 2});
            events.push_back({off, msg(0x80 | channel, note.pitch, 0), 1});
        }
        std::stable_sort(events.begin(), events.end(), [](const MidiEvent &a, const MidiEvent &b) {
            return a.tick != b.tick ? a.tick < b.tick : a.order < b.order;
        });

        QByteArray data;
        quint32 previous = 0;
        for (const MidiEvent &e : events) {
            appendVarLen(data, e.tick - previous);
            data.append(e.bytes);
            previous = e.tick;
        }
        appendVarLen(data, 0);
        data.append(metaEvent(0x2f, QByteArray()));
        midi.append("MTrk", 4);
        appendBe32(midi, static_cast<quint32>(data.size()));
        midi.append(data);
    }

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        error = file.errorString();
        return false;
    }
    if (file.write(midi) != midi.size() || !file.commit()) {
        error = file.errorString();
        return false;
    }
    return true;
}

bool exportNotesCsv(const Song &song, const std::vector<PresetInfo> &presets,
                    const QString &path, QString &error)
{
    auto quote = [](QString v) {
        v.replace(QLatin1Char('"'), QStringLiteral("\"\""));
        return QStringLiteral("\"%1\"").arg(v);
    };
    QString csv = QStringLiteral("Pista,Instrumento,Nota,Inicio (pulsos),Duración (pulsos),"
                                 "Inicio (s),Duración (s),Velocidad,Silenciada\n");
    for (std::size_t i = 0; i < song.tracks.size(); ++i) {
        const Track &track = song.tracks[i];
        const auto it = std::find_if(presets.begin(), presets.end(), [&track](const PresetInfo &p) {
            return p.bank == track.bank && p.preset == track.preset;
        });
        const QString instrument = it == presets.end()
            ? QStringLiteral("Banco %1 / Programa %2").arg(track.bank).arg(track.preset) : it->name;
        for (const Note &n : track.notes) {
            csv += QStringList{quote(track.name), quote(instrument), quote(pitchName(n.pitch)),
                               QString::number(n.start, 'f', 4), QString::number(n.length, 'f', 4),
                               QString::number(beatsToSeconds(n.start, song.bpm), 'f', 4),
                               QString::number(beatsToSeconds(n.length, song.bpm), 'f', 4),
                               QString::number(n.velocity),
                               n.muted ? QStringLiteral("sí") : QStringLiteral("no")}
                       .join(QLatin1Char(',')) + QLatin1Char('\n');
        }
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        error = file.errorString();
        return false;
    }
    const QByteArray bytes = csv.toUtf8();
    if (file.write(bytes) != bytes.size() || !file.commit()) {
        error = file.errorString();
        return false;
    }
    return true;
}

}  // namespace lcms
