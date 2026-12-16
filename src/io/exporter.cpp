#include "io/exporter.h"

#include "audio/fluid_synth_config.h"

#include <QFile>
#include <QSaveFile>

#include <fluidsynth.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace lcms {

namespace {

constexpr int kFlacBlockSize = 4096;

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

// ---------- byte helpers ----------

void putBytes(QByteArray &out, std::uint64_t value, int count, bool bigEndian)
{
    for (int i = 0; i < count; ++i) {
        const int shift = bigEndian ? (count - 1 - i) * 8 : i * 8;
        out.append(static_cast<char>((value >> shift) & 0xffU));
    }
}

void appendVarLen(QByteArray &out, std::uint32_t value)
{
    std::uint32_t buffer = value & 0x7fU;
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

QByteArray encodeSamples(const std::vector<float> &samples, SampleDepth depth, bool bigEndian)
{
    QByteArray out;
    for (float f : samples) {
        const float s = std::clamp(f, -1.0F, 1.0F);
        switch (depth) {
        case SampleDepth::Pcm16: {
            const auto v = static_cast<std::int32_t>(std::lrint(s * 32767.0F));
            putBytes(out, static_cast<std::uint32_t>(v) & 0xffffU, 2, bigEndian);
            break;
        }
        case SampleDepth::Pcm24: {
            const auto v = static_cast<std::int32_t>(std::lrint(static_cast<double>(s) * 8388607.0));
            putBytes(out, static_cast<std::uint32_t>(v) & 0xffffffU, 3, bigEndian);
            break;
        }
        case SampleDepth::Float32: {
            std::uint32_t raw = 0;
            std::memcpy(&raw, &s, sizeof(raw));
            putBytes(out, raw, 4, bigEndian);
            break;
        }
        }
    }
    return out;
}

void putExtended80(QByteArray &out, double value)
{
    int exponent = 0;
    const double fraction = std::frexp(value, &exponent);
    const auto mantissa = static_cast<std::uint64_t>(std::ldexp(fraction, 64));
    putBytes(out, static_cast<std::uint16_t>(exponent - 1 + 16383), 2, true);
    putBytes(out, mantissa, 8, true);
}

// ---------- container writers ----------

QByteArray buildWav(const std::vector<float> &samples, int channels, int rate, SampleDepth depth)
{
    QByteArray pcm = encodeSamples(samples, depth, false);
    if (pcm.size() % 2 != 0)
        pcm.append('\0');
    const bool isFloat = depth == SampleDepth::Float32;
    const int bits = depth == SampleDepth::Pcm24 ? 24 : (isFloat ? 32 : 16);
    const int align = channels * bits / 8;

    QByteArray out;
    out.append("RIFF", 4);
    putBytes(out, 36U + static_cast<std::uint32_t>(pcm.size()), 4, false);
    out.append("WAVEfmt ", 8);
    putBytes(out, 16, 4, false);
    putBytes(out, isFloat ? 3 : 1, 2, false);
    putBytes(out, channels, 2, false);
    putBytes(out, rate, 4, false);
    putBytes(out, static_cast<std::uint32_t>(rate * align), 4, false);
    putBytes(out, align, 2, false);
    putBytes(out, bits, 2, false);
    out.append("data", 4);
    putBytes(out, static_cast<std::uint32_t>(pcm.size()), 4, false);
    out.append(pcm);
    return out;
}

QByteArray buildAiff(const std::vector<float> &samples, int channels, int rate, SampleDepth depth)
{
    const QByteArray pcm = encodeSamples(samples, depth, true);
    const int bits = depth == SampleDepth::Pcm24 ? 24 : 16;
    const auto frames = static_cast<std::uint32_t>(samples.size() / static_cast<std::size_t>(channels));

    QByteArray comm;
    putBytes(comm, channels, 2, true);
    putBytes(comm, frames, 4, true);
    putBytes(comm, bits, 2, true);
    putExtended80(comm, rate);

    QByteArray ssnd;
    putBytes(ssnd, 0, 4, true);
    putBytes(ssnd, 0, 4, true);
    ssnd.append(pcm);

    QByteArray body;
    body.append("AIFF", 4);
    body.append("COMM", 4);
    putBytes(body, static_cast<std::uint32_t>(comm.size()), 4, true);
    body.append(comm);
    body.append("SSND", 4);
    putBytes(body, static_cast<std::uint32_t>(ssnd.size()), 4, true);
    body.append(ssnd);
    if (ssnd.size() % 2 != 0)
        body.append('\0');

    QByteArray out;
    out.append("FORM", 4);
    putBytes(out, static_cast<std::uint32_t>(body.size()), 4, true);
    out.append(body);
    return out;
}

QByteArray buildAu(const std::vector<float> &samples, int channels, int rate, SampleDepth depth)
{
    const QByteArray pcm = encodeSamples(samples, depth, true);
    QByteArray out;
    out.append(".snd", 4);
    putBytes(out, 24, 4, true);                                   // header size
    putBytes(out, static_cast<std::uint32_t>(pcm.size()), 4, true);
    putBytes(out, depth == SampleDepth::Pcm24 ? 4 : 3, 4, true);  // 4 = 24-bit linear, 3 = 16-bit linear
    putBytes(out, rate, 4, true);
    putBytes(out, channels, 4, true);
    out.append(pcm);
    return out;
}

// ---------- FLAC (lossless, fixed predictor + Rice coding, 16-bit) ----------

class BitWriter {
public:
    void put(std::uint64_t value, int count)
    {
        for (int i = count - 1; i >= 0; --i) {
            if (m_bit == 0)
                m_bytes.push_back(0);
            if ((value >> i) & 1U)
                m_bytes.back() = static_cast<std::uint8_t>(m_bytes.back() | (0x80U >> m_bit));
            m_bit = (m_bit + 1) % 8;
        }
    }
    void align()
    {
        while (m_bit != 0)
            put(0, 1);
    }
    std::vector<std::uint8_t> &bytes() { return m_bytes; }

private:
    std::vector<std::uint8_t> m_bytes;
    int m_bit = 0;
};

std::uint8_t crc8(const std::uint8_t *data, std::size_t size)
{
    std::uint8_t crc = 0;
    for (std::size_t i = 0; i < size; ++i) {
        crc = static_cast<std::uint8_t>(crc ^ data[i]);
        for (int b = 0; b < 8; ++b)
            crc = static_cast<std::uint8_t>((crc & 0x80U) ? ((crc << 1U) ^ 0x07U) : (crc << 1U));
    }
    return crc;
}

std::uint16_t crc16(const std::uint8_t *data, std::size_t size)
{
    std::uint16_t crc = 0;
    for (std::size_t i = 0; i < size; ++i) {
        crc = static_cast<std::uint16_t>(crc ^ (static_cast<std::uint16_t>(data[i]) << 8U));
        for (int b = 0; b < 8; ++b)
            crc = static_cast<std::uint16_t>((crc & 0x8000U) ? ((crc << 1U) ^ 0x8005U) : (crc << 1U));
    }
    return crc;
}

void putUtf8(BitWriter &w, std::uint64_t v)
{
    if (v < 0x80U) {
        w.put(v, 8);
        return;
    }
    int bytes = 2;
    while (bytes < 6 && v >= (1ULL << (5 * bytes + 1)))
        ++bytes;
    const auto lead = static_cast<std::uint64_t>((0xFFU << (8 - bytes)) & 0xFFU);
    w.put(lead | (v >> (6 * (bytes - 1))), 8);
    for (int i = bytes - 2; i >= 0; --i)
        w.put(0x80U | ((v >> (6 * i)) & 0x3FU), 8);
}

void encodeSubframe(BitWriter &w, const std::int32_t *s, std::size_t n)
{
    w.put(0, 1);    // zero padding
    w.put(10, 6);   // type FIXED, predictor order 2
    w.put(0, 1);    // no wasted bits
    w.put(static_cast<std::uint16_t>(s[0]), 16);
    w.put(static_cast<std::uint16_t>(s[1]), 16);

    std::vector<std::uint32_t> zigzag;
    zigzag.reserve(n - 2);
    for (std::size_t i = 2; i < n; ++i) {
        const std::int32_t residual = s[i] - (2 * s[i - 1] - s[i - 2]);
        const auto ur = static_cast<std::uint32_t>(residual);
        zigzag.push_back((ur << 1U) ^ (residual < 0 ? 0xFFFFFFFFU : 0U));
    }

    int best = 0;
    std::uint64_t bestBits = UINT64_MAX;
    for (int k = 0; k <= 14; ++k) {
        std::uint64_t bits = 0;
        for (std::uint32_t v : zigzag)
            bits += (v >> k) + 1 + static_cast<std::uint64_t>(k);
        if (bits < bestBits) {
            bestBits = bits;
            best = k;
        }
    }

    w.put(0, 2);            // residual coding: Rice, 4-bit parameter
    w.put(0, 4);            // one partition
    w.put(static_cast<std::uint64_t>(best), 4);
    for (std::uint32_t v : zigzag) {
        w.put(0, static_cast<int>(v >> best));
        w.put(1, 1);
        w.put(v & ((1U << best) - 1U), best);
    }
}

QByteArray buildFlac(const std::vector<float> &interleaved, int channels, int rate)
{
    const auto cc = static_cast<std::size_t>(channels);
    std::vector<std::vector<std::int32_t>> data(cc);
    const std::size_t frames = interleaved.size() / cc;
    for (std::size_t c = 0; c < cc; ++c) {
        data[c].resize(frames);
        for (std::size_t f = 0; f < frames; ++f) {
            const float s = std::clamp(interleaved[f * cc + c], -1.0F, 1.0F);
            data[c][f] = static_cast<std::int32_t>(std::lrint(s * 32767.0F));
        }
    }
    // Every frame needs at least 2 samples for the predictor; pad the tail when required.
    if (frames < 2 || frames % kFlacBlockSize == 1) {
        for (auto &ch : data)
            ch.push_back(0);
    }
    const std::size_t total = data[0].size();

    BitWriter w;
    for (char ch : {'f', 'L', 'a', 'C'})
        w.put(static_cast<std::uint8_t>(ch), 8);
    w.put(1, 1);                                  // last metadata block
    w.put(0, 7);                                  // STREAMINFO
    w.put(34, 24);
    w.put(kFlacBlockSize, 16);
    w.put(kFlacBlockSize, 16);
    w.put(0, 24);                                 // unknown min frame size
    w.put(0, 24);                                 // unknown max frame size
    w.put(static_cast<std::uint64_t>(rate), 20);
    w.put(static_cast<std::uint64_t>(channels - 1), 3);
    w.put(15, 5);                                 // 16 bits per sample
    w.put(total, 36);
    for (int i = 0; i < 16; ++i)
        w.put(0, 8);                              // MD5 not computed

    std::size_t index = 0;
    for (std::size_t start = 0; start < total; start += kFlacBlockSize, ++index) {
        const std::size_t n = std::min<std::size_t>(kFlacBlockSize, total - start);
        const std::size_t frameStart = w.bytes().size();

        w.put(0x3FFE, 14);                        // sync code
        w.put(0, 1);
        w.put(0, 1);                              // fixed block size
        w.put(7, 4);                              // block size stored as 16-bit (n - 1) after header
        w.put(0, 4);                              // sample rate from STREAMINFO
        w.put(static_cast<std::uint64_t>(channels - 1), 4);  // independent channels
        w.put(4, 3);                              // 16 bits per sample
        w.put(0, 1);
        putUtf8(w, index);
        w.put(n - 1, 16);
        w.align();
        const std::uint8_t *base = w.bytes().data() + frameStart;
        w.put(crc8(base, w.bytes().size() - frameStart), 8);

        for (std::size_t c = 0; c < cc; ++c)
            encodeSubframe(w, data[c].data() + start, n);
        w.align();

        const std::uint8_t *frameBase = w.bytes().data() + frameStart;
        w.put(crc16(frameBase, w.bytes().size() - frameStart), 16);
    }

    return QByteArray(reinterpret_cast<const char *>(w.bytes().data()), static_cast<qsizetype>(w.bytes().size()));
}

// ---------- rendering ----------

bool renderSong(const Song &song, const QString &soundFontPath, const ExportOptions &options,
                std::vector<float> &out, QString &error)
{
    SynthHandle h;
    h.settings = new_fluid_settings();
    if (!h.settings) {
        error = QStringLiteral("No se pudo crear FluidSynth.");
        return false;
    }
    if (!configureSynthSettings(h.settings, static_cast<double>(options.sampleRate), song.volume)) {
        error = QStringLiteral("No se pudo configurar FluidSynth para la exportación.");
        return false;
    }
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
    applySynthEffects(h.synth, song.effects);

    const double rate = options.sampleRate;
    const double framesPerBeat = rate * 60.0 / song.bpm;
    std::vector<RenderEvent> events;
    double endBeat = 0.0;
    for (std::size_t i = 0; i < song.tracks.size(); ++i) {
        const Track &track = song.tracks[i];
        const int channel = channelForTrack(i);
        if (!applySynthTrack(h.synth, sfid, channel, track, trackAudible(song, i))) {
            error = QStringLiteral("El SoundFont no contiene el banco %1 / programa %2 de la pista «%3».")
                        .arg(track.bank).arg(track.preset).arg(track.name);
            return false;
        }
        for (const Note &note : track.notes) {
            if (!noteAudible(song, i, note))
                continue;
            events.push_back({static_cast<std::int64_t>(std::llround(note.start * framesPerBeat)), true,
                              channel, note.pitch, note.velocity});
            events.push_back({static_cast<std::int64_t>(std::llround((note.start + note.length) * framesPerBeat)),
                              false, channel, note.pitch, 0});
            endBeat = std::max(endBeat, note.start + note.length);
        }
    }
    std::stable_sort(events.begin(), events.end(), [](const RenderEvent &a, const RenderEvent &b) {
        return a.frame != b.frame ? a.frame < b.frame : (!a.on && b.on);
    });

    // Match the transport's minimum/full-bar timeline, then leave room for effect tails.
    endBeat = std::max(endBeat, songLengthBeats(song));
    const auto total = static_cast<std::int64_t>(std::llround((endBeat * 60.0 / song.bpm + options.tailSeconds) * rate));
    std::vector<float> left;
    std::vector<float> right;
    left.reserve(static_cast<std::size_t>(total));
    right.reserve(static_cast<std::size_t>(total));

    std::int64_t pos = 0;
    std::vector<float> lb(512), rb(512);
    auto renderUntil = [&](std::int64_t target) {
        while (pos < target) {
            const int n = static_cast<int>(std::min<std::int64_t>(512, target - pos));
            if (fluid_synth_write_float(h.synth, n, lb.data(), 0, 1, rb.data(), 0, 1) != FLUID_OK)
                return false;
            left.insert(left.end(), lb.begin(), lb.begin() + n);
            right.insert(right.end(), rb.begin(), rb.begin() + n);
            pos += n;
        }
        return true;
    };
    for (const RenderEvent &e : events) {
        if (!renderUntil(std::clamp(e.frame, std::int64_t{0}, total))) {
            error = QStringLiteral("FluidSynth falló durante el renderizado de audio.");
            return false;
        }
        if (e.on) fluid_synth_noteon(h.synth, e.channel, e.pitch, e.velocity);
        else fluid_synth_noteoff(h.synth, e.channel, e.pitch);
    }
    if (!renderUntil(total)) {
        error = QStringLiteral("FluidSynth falló al finalizar el renderizado de audio.");
        return false;
    }

    out.clear();
    out.reserve(left.size() * static_cast<std::size_t>(options.channels));
    for (std::size_t i = 0; i < left.size(); ++i) {
        if (options.channels == 1) {
            out.push_back((left[i] + right[i]) * 0.5F);
        } else {
            out.push_back(left[i]);
            out.push_back(right[i]);
        }
    }
    return true;
}

bool writeFile(const QString &path, const QByteArray &data, QString &error)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        error = file.errorString();
        return false;
    }
    if (file.write(data) != data.size() || !file.commit()) {
        error = file.errorString();
        return false;
    }
    return true;
}

}  // namespace

bool depthSupported(AudioFormat format, SampleDepth depth)
{
    switch (format) {
    case AudioFormat::Wav:
        return true;
    case AudioFormat::Aiff:
    case AudioFormat::Au:
    case AudioFormat::Raw:
        return depth != SampleDepth::Float32;
    case AudioFormat::Flac:
        return depth == SampleDepth::Pcm16;
    }
    return false;
}

QString formatName(AudioFormat format)
{
    switch (format) {
    case AudioFormat::Wav: return QStringLiteral("WAV");
    case AudioFormat::Aiff: return QStringLiteral("AIFF");
    case AudioFormat::Au: return QStringLiteral("AU (Sun)");
    case AudioFormat::Flac: return QStringLiteral("FLAC (sin pérdida)");
    case AudioFormat::Raw: return QStringLiteral("PCM crudo");
    }
    return {};
}

QString formatSuffix(AudioFormat format)
{
    switch (format) {
    case AudioFormat::Wav: return QStringLiteral("wav");
    case AudioFormat::Aiff: return QStringLiteral("aiff");
    case AudioFormat::Au: return QStringLiteral("au");
    case AudioFormat::Flac: return QStringLiteral("flac");
    case AudioFormat::Raw: return QStringLiteral("pcm");
    }
    return {};
}

bool exportAudio(const Song &song, const QString &soundFontPath, const QString &path,
                 const ExportOptions &options, QString &error)
{
    if (!depthSupported(options.format, options.depth)) {
        error = QStringLiteral("Esa profundidad no está disponible para este formato.");
        return false;
    }
    if (options.sampleRate < 8000 || options.sampleRate > 192000 ||
        (options.channels != 1 && options.channels != 2) || options.tailSeconds < 0.0 ||
        !std::isfinite(options.tailSeconds) || song.bpm < 30.0 || song.bpm > 300.0) {
        error = QStringLiteral("Los parámetros de exportación o el tempo del proyecto no son válidos.");
        return false;
    }
    if (soundFontPath.isEmpty() || !QFile::exists(soundFontPath)) {
        error = QStringLiteral("No se encuentra el SoundFont asociado al proyecto.");
        return false;
    }
    std::vector<float> samples;
    if (!renderSong(song, soundFontPath, options, samples, error))
        return false;

    QByteArray data;
    switch (options.format) {
    case AudioFormat::Wav:
        data = buildWav(samples, options.channels, options.sampleRate, options.depth);
        break;
    case AudioFormat::Aiff:
        data = buildAiff(samples, options.channels, options.sampleRate, options.depth);
        break;
    case AudioFormat::Au:
        data = buildAu(samples, options.channels, options.sampleRate, options.depth);
        break;
    case AudioFormat::Flac:
        data = buildFlac(samples, options.channels, options.sampleRate);
        break;
    case AudioFormat::Raw:
        data = encodeSamples(samples, options.depth, false);
        break;
    }
    return writeFile(path, data, error);
}

bool exportMidi(const Song &song, const QString &path, QString &error)
{
    auto meta = [](std::uint8_t type, const QByteArray &payload) {
        QByteArray m;
        m.append(static_cast<char>(0xff));
        m.append(static_cast<char>(type));
        appendVarLen(m, static_cast<std::uint32_t>(payload.size()));
        m.append(payload);
        return m;
    };
    auto message = [](int status, int a, int b) {
        QByteArray m;
        m.append(static_cast<char>(status));
        m.append(static_cast<char>(a));
        m.append(static_cast<char>(b));
        return m;
    };
    auto programChange = [](int status, int program) {
        QByteArray m;
        m.append(static_cast<char>(status));
        m.append(static_cast<char>(program));
        return m;
    };

    QByteArray midi;
    midi.append("MThd", 4);
    putBytes(midi, 6, 4, true);
    putBytes(midi, 1, 2, true);
    putBytes(midi, static_cast<std::uint64_t>(song.tracks.size() + 1), 2, true);
    putBytes(midi, kTicksPerBeat, 2, true);

    QByteArray conductor;
    const auto micros = static_cast<std::uint32_t>(std::llround(60000000.0 / song.bpm));
    QByteArray tempo;
    tempo.append(static_cast<char>((micros >> 16U) & 0xffU));
    tempo.append(static_cast<char>((micros >> 8U) & 0xffU));
    tempo.append(static_cast<char>(micros & 0xffU));
    appendVarLen(conductor, 0);
    conductor.append(meta(0x51, tempo));
    appendVarLen(conductor, 0);
    conductor.append(meta(0x58, QByteArray::fromHex("04021808")));
    appendVarLen(conductor, 0);
    conductor.append(meta(0x2f, QByteArray()));
    midi.append("MTrk", 4);
    putBytes(midi, static_cast<std::uint64_t>(conductor.size()), 4, true);
    midi.append(conductor);

    for (std::size_t i = 0; i < song.tracks.size(); ++i) {
        const Track &track = song.tracks[i];
        const int channel = channelForTrack(i);
        const int volume = trackAudible(song, i) ? track.volume : 0;
        struct Ev { std::uint32_t tick; QByteArray bytes; int order; };
        std::vector<Ev> events = {
            {0, message(0xb0 | channel, 0, (track.bank >> 7) & 0x7f), 0},
            {0, message(0xb0 | channel, 32, track.bank & 0x7f), 0},
            {0, programChange(0xc0 | channel, track.preset & 0x7f), 1},
            {0, message(0xb0 | channel, 7, volume), 1},
            {0, message(0xb0 | channel, 10, track.pan), 1},
            {0, message(0xb0 | channel, 91, track.reverbSend), 1},
            {0, message(0xb0 | channel, 93, track.chorusSend), 1},
        };
        for (const Note &note : track.notes) {
            if (!noteAudible(song, i, note))
                continue;
            const auto on = static_cast<std::uint32_t>(std::llround(note.start * kTicksPerBeat));
            const auto off = static_cast<std::uint32_t>(std::llround((note.start + note.length) * kTicksPerBeat));
            events.push_back({on, message(0x90 | channel, note.pitch, note.velocity), 2});
            events.push_back({off, message(0x80 | channel, note.pitch, 0), 1});
        }
        std::stable_sort(events.begin(), events.end(), [](const Ev &a, const Ev &b) {
            return a.tick != b.tick ? a.tick < b.tick : a.order < b.order;
        });

        QByteArray data;
        std::uint32_t previous = 0;
        for (const Ev &e : events) {
            appendVarLen(data, e.tick - previous);
            data.append(e.bytes);
            previous = e.tick;
        }
        appendVarLen(data, 0);
        data.append(meta(0x2f, QByteArray()));
        midi.append("MTrk", 4);
        putBytes(midi, static_cast<std::uint64_t>(data.size()), 4, true);
        midi.append(data);
    }
    return writeFile(path, midi, error);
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
            const QStringList columns = {
                quote(track.name), quote(instrument), quote(pitchName(n.pitch)),
                QString::number(n.start, 'f', 4), QString::number(n.length, 'f', 4),
                QString::number(beatsToSeconds(n.start, song.bpm), 'f', 4),
                QString::number(beatsToSeconds(n.length, song.bpm), 'f', 4),
                QString::number(n.velocity),
                n.muted ? QStringLiteral("sí") : QStringLiteral("no")};
            csv += columns.join(QLatin1Char(',')) + QLatin1Char('\n');
        }
    }
    return writeFile(path, csv.toUtf8(), error);
}

}  // namespace lcms
