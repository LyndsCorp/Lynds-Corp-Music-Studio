#include <QApplication>
#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSink>
#include <QByteArray>
#include <QCoreApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColor>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QLayout>
#include <QLayoutItem>
#include <QList>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QIODevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMainWindow>
#include <QMessageBox>
#include <QMouseEvent>
#include <QMediaDevices>
#include <QPainter>
#include <QPushButton>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QStatusBar>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTabWidget>
#include <QTimer>
#include <QTextStream>
#include <QVBoxLayout>
#include <QWidget>
#include <QSizePolicy>
#include <QVariant>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

#include <fluidsynth.h>

namespace {

constexpr int kSampleRate = 44100;
constexpr int kLowestPitch = 36;
constexpr int kHighestPitch = 96;
constexpr int kPitchRows = kHighestPitch - kLowestPitch + 1;
constexpr int kRowHeight = 15;
constexpr int kTopMargin = 30;
constexpr int kKeyWidth = 66;
constexpr double kBeatWidth = 48.0;
constexpr double kDefaultSnap = 0.25;
constexpr int kMaximumTracks = 15;
constexpr int kPreviewChannel = 9; // MIDI channel 10 is kept free for SoundFont auditioning.
constexpr int kTicksPerBeat = 480;

struct Note {
    int pitch = 60;
    double start = 0.0;
    double length = 1.0;
    int velocity = 100;
};

struct Track {
    QString name;
    int bank = 0;
    int preset = 0;
    QColor color = QColor("#6c9df5");
    int volume = 100;
    int pan = 64;
    int reverbSend = 75;
    int chorusSend = 35;
    bool muted = false;
    bool solo = false;
    std::vector<Note> notes;
};

struct Effects {
    bool reverbEnabled = true;
    double reverbRoom = 0.65;
    double reverbDamping = 0.35;
    double reverbWidth = 100.0;
    double reverbLevel = 0.42;
    bool chorusEnabled = true;
    int chorusVoices = 3;
    double chorusLevel = 0.35;
    double chorusSpeed = 0.25;
    double chorusDepth = 7.0;
};

struct Song {
    double bpm = 110.0;
    double volume = 0.72;
    bool loop = true;
    QString soundFontPath;
    Effects effects;
    std::vector<Track> tracks;
};

struct PresetInfo {
    QString name;
    int bank = 0;
    int preset = 0;
};

int channelForTrack(std::size_t trackIndex)
{
    const int index = static_cast<int>(trackIndex);
    return index < 9 ? index : index + 1;
}

QString pitchName(int midiPitch)
{
    static const char *names[] = {"Do", "Do♯", "Re", "Re♯", "Mi", "Fa", "Fa♯", "Sol", "Sol♯", "La", "La♯", "Si"};
    const int pitchClass = ((midiPitch % 12) + 12) % 12;
    const int octave = midiPitch / 12 - 1;
    return QString::fromUtf8(names[pitchClass]) + QString::number(octave);
}

QColor trackColor(std::size_t index)
{
    static const QColor colors[] = {
        QColor("#6c9df5"), QColor("#55c6a9"), QColor("#e8a65b"),
        QColor("#bd91ef"), QColor("#ed8295"), QColor("#7cbad8"),
        QColor("#b7c96a"), QColor("#e08a5b"), QColor("#d28ac7")
    };
    return colors[index % (sizeof(colors) / sizeof(colors[0]))];
}

bool trackIsAudible(const Song &song, std::size_t index)
{
    const bool anySolo = std::any_of(song.tracks.begin(), song.tracks.end(), [](const Track &track) {
        return track.solo;
    });
    const Track &track = song.tracks[index];
    return !track.muted && (!anySolo || track.solo);
}

class FluidSynthOutputDevice final : public QIODevice {
public:
    FluidSynthOutputDevice(fluid_synth_t *synth, const QAudioFormat &format, QObject *parent = nullptr)
        : QIODevice(parent), synth_(synth), format_(format)
    {
        open(QIODevice::ReadOnly);
    }

    bool isSequential() const override { return true; }

protected:
    qint64 readData(char *data, qint64 maxSize) override
    {
        if (!synth_ || !data || maxSize <= 0)
            return 0;

        const int channels = format_.channelCount();
        const int bytesPerSample = format_.bytesPerSample();
        const int bytesPerFrame = channels * bytesPerSample;
        if (channels <= 0 || bytesPerSample <= 0 || bytesPerFrame <= 0)
            return -1;

        qint64 available = pending_.size() - pendingOffset_;
        while (available < maxSize) {
            const qint64 missing = maxSize - available;
            const qint64 requestedFrames = (missing + bytesPerFrame - 1) / bytesPerFrame;
            const int frames = static_cast<int>(std::min<qint64>(requestedFrames, 8192));
            if (frames <= 0)
                return -1;

            std::vector<float> left(static_cast<std::size_t>(frames));
            std::vector<float> right(static_cast<std::size_t>(frames));
            if (fluid_synth_write_float(synth_, frames, left.data(), 0, 1,
                                        right.data(), 0, 1) != FLUID_OK) {
                return -1;
            }

            const qint64 blockBytes = static_cast<qint64>(frames) * bytesPerFrame;
            QByteArray block(static_cast<qsizetype>(blockBytes), Qt::Uninitialized);
            char *destination = block.data();
            const QAudioFormat::SampleFormat sampleFormat = format_.sampleFormat();

            for (int frame = 0; frame < frames; ++frame) {
                const float l = std::clamp(left[static_cast<std::size_t>(frame)], -1.0F, 1.0F);
                const float r = std::clamp(right[static_cast<std::size_t>(frame)], -1.0F, 1.0F);
                for (int channel = 0; channel < channels; ++channel) {
                    float sample = 0.0F;
                    if (channels == 1) {
                        sample = (l + r) * 0.5F;
                    } else if (channel == 0) {
                        sample = l;
                    } else if (channel == 1) {
                        sample = r;
                    }

                    writeSample(destination, sample, sampleFormat);
                    destination += bytesPerSample;
                }
            }

            pending_.append(block);
            available += blockBytes;
        }

        const qint64 count = std::min(maxSize, available);
        std::memcpy(data, pending_.constData() + pendingOffset_, static_cast<std::size_t>(count));
        pendingOffset_ += count;
        if (pendingOffset_ >= pending_.size()) {
            pending_.clear();
            pendingOffset_ = 0;
        }
        return count;
    }

    qint64 writeData(const char *, qint64) override { return -1; }

private:
    static void writeSample(char *destination, float sample, QAudioFormat::SampleFormat format)
    {
        switch (format) {
        case QAudioFormat::UInt8: {
            const auto value = static_cast<quint8>(std::lround((sample * 0.5F + 0.5F) * 255.0F));
            std::memcpy(destination, &value, sizeof(value));
            break;
        }
        case QAudioFormat::Int16: {
            const auto value = static_cast<qint16>(std::lround(sample * 32767.0F));
            std::memcpy(destination, &value, sizeof(value));
            break;
        }
        case QAudioFormat::Int32: {
            const auto value = static_cast<qint32>(std::llround(
                static_cast<double>(sample) * static_cast<double>(std::numeric_limits<qint32>::max())));
            std::memcpy(destination, &value, sizeof(value));
            break;
        }
        case QAudioFormat::Float:
            std::memcpy(destination, &sample, sizeof(sample));
            break;
        case QAudioFormat::Unknown:
        default:
            break;
        }
    }

    fluid_synth_t *synth_ = nullptr;
    QAudioFormat format_;
    QByteArray pending_;
    qint64 pendingOffset_ = 0;
};

class AudioEngine {
public:
    AudioEngine()
    {
        const QAudioDevice output = QMediaDevices::defaultAudioOutput();
        QAudioFormat outputFormat;
        if (!output.isNull()) {
            outputFormat = output.preferredFormat();
            if (outputFormat.sampleRate() > 0 && outputFormat.channelCount() > 0 &&
                outputFormat.bytesPerSample() > 0 &&
                outputFormat.sampleFormat() != QAudioFormat::Unknown) {
                outputSampleRate_ = outputFormat.sampleRate();
                outputDeviceName_ = output.description();
            } else {
                outputError_ = QStringLiteral("KDE ha anunciado una salida de audio, pero Qt no ha recibido un formato compatible.");
            }
        } else {
            outputError_ = QStringLiteral("Qt no encuentra la salida de audio predeterminada de KDE. Comprueba que PipeWire o PulseAudio esté iniciado.");
        }

        settings_ = new_fluid_settings();
        if (!settings_)
            return;

        fluid_settings_setnum(settings_, "synth.sample-rate", static_cast<double>(outputSampleRate_));
        fluid_settings_setnum(settings_, "synth.gain", 0.72);
        fluid_settings_setint(settings_, "synth.polyphony", 512);
        fluid_settings_setint(settings_, "synth.reverb.active", 1);
        fluid_settings_setint(settings_, "synth.chorus.active", 1);
        synth_ = new_fluid_synth(settings_);
        if (!synth_)
            return;

        if (!output.isNull() && outputError_.isEmpty()) {
            outputSource_ = std::make_unique<FluidSynthOutputDevice>(synth_, outputFormat);
            outputSink_ = std::make_unique<QAudioSink>(output, outputFormat);
            outputSink_->setBufferSize(outputSampleRate_ * outputFormat.bytesPerFrame() / 4);
            outputSink_->start(outputSource_.get());
            if (static_cast<int>(outputSink_->error()) != 0) {
                outputError_ = QStringLiteral("Qt no pudo abrir «%1». Selecciona una salida en Preferencias del sistema → Sonido y comprueba PipeWire/PulseAudio.")
                                   .arg(outputDeviceName_);
                outputSink_->stop();
                outputSink_.reset();
                outputSource_.reset();
            } else {
                outputReady_ = true;
            }
        }
    }

    ~AudioEngine()
    {
        if (outputSink_)
            outputSink_->stop();
        outputSink_.reset();
        outputSource_.reset();
        if (synth_)
            delete_fluid_synth(synth_);
        if (settings_)
            delete_fluid_settings(settings_);
    }

    AudioEngine(const AudioEngine &) = delete;
    AudioEngine &operator=(const AudioEngine &) = delete;

    bool available() const { return synth_ != nullptr; }
    bool audioOutputAvailable() const { return outputReady_ && outputSink_ != nullptr; }
    QString audioOutputError() const { return outputError_; }
    QString audioOutputName() const { return outputDeviceName_; }
    int soundFontId() const { return soundFontId_; }

    bool loadSoundFont(const QString &path, QString *error)
    {
        if (!synth_) {
            if (error)
                *error = QStringLiteral("No se pudo iniciar FluidSynth.");
            return false;
        }

        const QByteArray encodedPath = QFile::encodeName(path);
        const int newId = fluid_synth_sfload(synth_, encodedPath.constData(), 1);
        if (newId == FLUID_FAILED) {
            if (error)
                *error = QStringLiteral("FluidSynth no pudo abrir ese archivo SoundFont.");
            return false;
        }

        const int oldId = soundFontId_;
        soundFontId_ = newId;
        if (oldId >= 0 && oldId != newId)
            fluid_synth_sfunload(synth_, oldId, 1);
        return true;
    }

    void unloadSoundFont()
    {
        if (!synth_ || soundFontId_ < 0)
            return;
        allSoundsOff();
        fluid_synth_sfunload(synth_, soundFontId_, 1);
        soundFontId_ = -1;
    }

    std::vector<PresetInfo> presets() const
    {
        std::vector<PresetInfo> result;
        if (!synth_ || soundFontId_ < 0)
            return result;

        fluid_sfont_t *soundFont = fluid_synth_get_sfont_by_id(synth_, soundFontId_);
        if (!soundFont)
            return result;

        fluid_sfont_iteration_start(soundFont);
        while (fluid_preset_t *preset = fluid_sfont_iteration_next(soundFont)) {
            const char *rawName = fluid_preset_get_name(preset);
            result.push_back({QString::fromUtf8(rawName ? rawName : "Instrumento"),
                              fluid_preset_get_banknum(preset), fluid_preset_get_num(preset)});
        }
        std::sort(result.begin(), result.end(), [](const PresetInfo &a, const PresetInfo &b) {
            if (a.bank != b.bank)
                return a.bank < b.bank;
            return a.preset < b.preset;
        });
        return result;
    }

    void selectProgram(int channel, int bank, int preset)
    {
        if (synth_ && soundFontId_ >= 0)
            fluid_synth_program_select(synth_, channel, soundFontId_, bank, preset);
    }

    void applyTrack(int channel, const Track &track, bool audible)
    {
        if (!synth_)
            return;
        selectProgram(channel, track.bank, track.preset);
        applyTrackSettings(channel, track, audible);
    }

    void applyTrackSettings(int channel, const Track &track, bool audible)
    {
        if (!synth_)
            return;
        fluid_synth_cc(synth_, channel, 7, audible ? track.volume : 0);
        fluid_synth_cc(synth_, channel, 10, track.pan);
        fluid_synth_cc(synth_, channel, 91, track.reverbSend);
        fluid_synth_cc(synth_, channel, 93, track.chorusSend);
    }

    void applyEffects(const Effects &effects)
    {
        if (!synth_)
            return;
        fluid_synth_set_reverb(synth_, effects.reverbRoom, effects.reverbDamping,
                               effects.reverbWidth, effects.reverbEnabled ? effects.reverbLevel : 0.0);
        fluid_synth_set_chorus(synth_, effects.chorusVoices,
                               effects.chorusEnabled ? effects.chorusLevel : 0.0,
                               effects.chorusSpeed, effects.chorusDepth, FLUID_CHORUS_MOD_SINE);
    }

    void noteOn(int channel, int pitch, int velocity)
    {
        if (synth_)
            fluid_synth_noteon(synth_, channel, pitch, velocity);
    }

    void noteOff(int channel, int pitch)
    {
        if (synth_)
            fluid_synth_noteoff(synth_, channel, pitch);
    }

    void setGain(float gain)
    {
        if (synth_)
            fluid_synth_set_gain(synth_, gain);
    }

    void allSoundsOff()
    {
        if (!synth_)
            return;
        for (int channel = 0; channel < 16; ++channel)
            fluid_synth_all_sounds_off(synth_, channel);
    }

    void allSoundsOff(int channel)
    {
        if (synth_)
            fluid_synth_all_sounds_off(synth_, channel);
    }

private:
    fluid_settings_t *settings_ = nullptr;
    fluid_synth_t *synth_ = nullptr;
    std::unique_ptr<FluidSynthOutputDevice> outputSource_;
    std::unique_ptr<QAudioSink> outputSink_;
    int soundFontId_ = -1;
    int outputSampleRate_ = kSampleRate;
    QString outputDeviceName_;
    QString outputError_;
    bool outputReady_ = false;
};

class PianoRoll final : public QWidget {
public:
    explicit PianoRoll(Song *song, QWidget *parent = nullptr)
        : QWidget(parent), song_(song)
    {
        setMouseTracking(true);
        updateExtent();
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    void setTrackIndex(int index)
    {
        trackIndex_ = index;
        selectedNote_ = -1;
        interaction_ = Interaction::None;
        updateExtent();
        update();
        notifySelection();
    }

    void setSnap(double snap) { snap_ = std::max(0.0625, snap); }
    void setPlayhead(double beat) { playhead_ = beat; update(); }
    void setCallbacks(std::function<void()> beforeEdit, std::function<void()> changed,
                      std::function<void()> selectionChanged)
    {
        beforeEdit_ = std::move(beforeEdit);
        changed_ = std::move(changed);
        selectionChanged_ = std::move(selectionChanged);
    }

    void refresh() { updateExtent(); update(); }
    int selectedNoteIndex() const { return selectedNote_; }

    void setSelectedVelocity(int velocity)
    {
        if (!validSelectedNote())
            return;
        const int newVelocity = std::clamp(velocity, 1, 127);
        Note &note = song_->tracks[static_cast<std::size_t>(trackIndex_)].notes[static_cast<std::size_t>(selectedNote_)];
        if (note.velocity == newVelocity)
            return;
        if (beforeEdit_)
            beforeEdit_();
        note.velocity = newVelocity;
        update();
        if (changed_)
            changed_();
    }

    void deleteSelectedNote()
    {
        if (!validSelectedNote())
            return;
        if (beforeEdit_)
            beforeEdit_();
        auto &notes = song_->tracks[static_cast<std::size_t>(trackIndex_)].notes;
        notes.erase(notes.begin() + selectedNote_);
        selectedNote_ = -1;
        updateExtent();
        update();
        notifySelection();
        if (changed_)
            changed_();
    }

    void duplicateSelectedNote()
    {
        if (!validSelectedNote())
            return;
        if (beforeEdit_)
            beforeEdit_();
        auto &notes = song_->tracks[static_cast<std::size_t>(trackIndex_)].notes;
        Note copy = notes[static_cast<std::size_t>(selectedNote_)];
        copy.start += copy.length;
        notes.push_back(copy);
        selectedNote_ = static_cast<int>(notes.size()) - 1;
        updateExtent();
        update();
        notifySelection();
        if (changed_)
            changed_();
    }

    void quantizeSelectedNote()
    {
        if (!validSelectedNote())
            return;
        if (beforeEdit_)
            beforeEdit_();
        Note &note = song_->tracks[static_cast<std::size_t>(trackIndex_)].notes[static_cast<std::size_t>(selectedNote_)];
        note.start = snapBeat(note.start);
        note.length = std::max(snap_, snapBeat(note.length));
        updateExtent();
        update();
        if (changed_)
            changed_();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.fillRect(rect(), QColor("#171d29"));

        const int gridBottom = kTopMargin + kPitchRows * kRowHeight;
        painter.fillRect(QRect(0, 0, kKeyWidth, height()), QColor("#222b3a"));
        painter.fillRect(QRect(kKeyWidth, 0, width() - kKeyWidth, kTopMargin), QColor("#202939"));

        for (int row = 0; row < kPitchRows; ++row) {
            const int pitch = kHighestPitch - row;
            const int y = kTopMargin + row * kRowHeight;
            const int pitchClass = pitch % 12;
            const bool blackKey = pitchClass == 1 || pitchClass == 3 || pitchClass == 6 || pitchClass == 8 || pitchClass == 10;
            painter.fillRect(QRect(kKeyWidth, y, width() - kKeyWidth, kRowHeight),
                             blackKey ? QColor("#1b2432") : QColor("#202a39"));
            painter.fillRect(QRect(0, y, kKeyWidth - 1, kRowHeight),
                             blackKey ? QColor("#303b4d") : QColor("#e4e9f1"));
            painter.setPen(blackKey ? QColor("#d4ddeb") : QColor("#334155"));
            painter.drawText(QRect(5, y, kKeyWidth - 10, kRowHeight), Qt::AlignVCenter | Qt::AlignRight,
                             pitchName(pitch));
            painter.setPen(QColor("#344154"));
            painter.drawLine(kKeyWidth, y, width(), y);
        }

        const double beatsVisible = static_cast<double>(width() - kKeyWidth) / kBeatWidth;
        const int lastBeat = static_cast<int>(std::ceil(beatsVisible));
        for (int beat = 0; beat <= lastBeat; ++beat) {
            const int x = kKeyWidth + static_cast<int>(std::lround(static_cast<double>(beat) * kBeatWidth));
            const bool bar = (beat % 4) == 0;
            painter.setPen(QPen(bar ? QColor("#66758c") : QColor("#354256"), bar ? 1.5 : 1.0));
            painter.drawLine(x, 0, x, gridBottom);
            if (bar) {
                painter.setPen(QColor("#d6e0ef"));
                painter.drawText(QRect(x + 5, 5, 60, 18), Qt::AlignLeft | Qt::AlignVCenter,
                                 QStringLiteral("Compás %1").arg(beat / 4 + 1));
            }
        }

        if (trackIndex_ >= 0 && trackIndex_ < static_cast<int>(song_->tracks.size())) {
            const Track &track = song_->tracks[static_cast<std::size_t>(trackIndex_)];
            for (std::size_t i = 0; i < track.notes.size(); ++i)
                drawNote(painter, track.notes[i], track.color, static_cast<int>(i) == selectedNote_);
        }
        if (interaction_ == Interaction::Create)
            drawNote(painter, draft_, QColor("#7bc6a5"), false, true);

        if (playhead_ >= 0.0) {
            const int x = kKeyWidth + static_cast<int>(std::lround(playhead_ * kBeatWidth));
            painter.setPen(QPen(QColor("#ffcf70"), 2));
            painter.drawLine(x, 0, x, gridBottom);
            painter.setBrush(QColor("#ffcf70"));
            painter.setPen(Qt::NoPen);
            painter.drawEllipse(QPoint(x, 24), 4, 4);
        }
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (trackIndex_ < 0 || trackIndex_ >= static_cast<int>(song_->tracks.size()))
            return;
        const QPoint point = event->position().toPoint();
        auto &notes = song_->tracks[static_cast<std::size_t>(trackIndex_)].notes;

        if (event->button() == Qt::RightButton) {
            const int hit = hitNote(point);
            if (hit >= 0) {
                if (beforeEdit_)
                    beforeEdit_();
                notes.erase(notes.begin() + hit);
                selectedNote_ = -1;
                updateExtent();
                update();
                notifySelection();
                if (changed_)
                    changed_();
            }
            return;
        }
        if (event->button() != Qt::LeftButton || point.y() < kTopMargin || point.x() < kKeyWidth)
            return;

        editChanged_ = false;
        if (beforeEdit_)
            beforeEdit_();
        pressPoint_ = point;
        const int hit = hitNote(point);
        if (hit >= 0) {
            selectedNote_ = hit;
            originalNote_ = notes[static_cast<std::size_t>(hit)];
            const QRect rect = noteRect(originalNote_);
            interaction_ = point.x() >= rect.right() - 9 ? Interaction::Resize : Interaction::Move;
        } else {
            interaction_ = Interaction::Create;
            draft_.pitch = pitchAt(point.y());
            draft_.start = beatAt(point.x());
            draft_.length = snap_;
            draft_.velocity = 100;
            selectedNote_ = -1;
        }
        update();
        notifySelection();
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (interaction_ == Interaction::None || trackIndex_ < 0 ||
            trackIndex_ >= static_cast<int>(song_->tracks.size()))
            return;

        const QPoint point = event->position().toPoint();
        auto &notes = song_->tracks[static_cast<std::size_t>(trackIndex_)].notes;
        if (interaction_ == Interaction::Create) {
            const double end = snapBeat(beatAt(point.x()));
            draft_.length = std::max(snap_, end - draft_.start);
            draft_.pitch = pitchAt(point.y());
            editChanged_ = true;
        } else if (selectedNote_ >= 0 && selectedNote_ < static_cast<int>(notes.size())) {
            Note &note = notes[static_cast<std::size_t>(selectedNote_)];
            const double deltaBeat = static_cast<double>(point.x() - pressPoint_.x()) / kBeatWidth;
            if (interaction_ == Interaction::Move) {
                note.start = std::max(0.0, snapBeat(originalNote_.start + deltaBeat));
                const int deltaPitch = static_cast<int>(std::lround(static_cast<double>(pressPoint_.y() - point.y()) /
                                                                    static_cast<double>(kRowHeight)));
                note.pitch = std::clamp(originalNote_.pitch + deltaPitch, kLowestPitch, kHighestPitch);
            } else {
                note.length = std::max(snap_, snapBeat(originalNote_.length + deltaBeat));
            }
            editChanged_ = note.pitch != originalNote_.pitch ||
                           std::abs(note.start - originalNote_.start) > 0.000001 ||
                           std::abs(note.length - originalNote_.length) > 0.000001;
        }
        updateExtent();
        update();
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton || interaction_ == Interaction::None)
            return;
        const bool changed = editChanged_ || interaction_ == Interaction::Create;
        if (interaction_ == Interaction::Create) {
            auto &notes = song_->tracks[static_cast<std::size_t>(trackIndex_)].notes;
            notes.push_back(draft_);
            selectedNote_ = static_cast<int>(notes.size()) - 1;
        }
        interaction_ = Interaction::None;
        editChanged_ = false;
        updateExtent();
        update();
        notifySelection();
        if (changed && changed_)
            changed_();
    }

private:
    enum class Interaction { None, Create, Move, Resize };

    bool validSelectedNote() const
    {
        return trackIndex_ >= 0 && trackIndex_ < static_cast<int>(song_->tracks.size()) &&
               selectedNote_ >= 0 &&
               selectedNote_ < static_cast<int>(song_->tracks[static_cast<std::size_t>(trackIndex_)].notes.size());
    }

    void notifySelection()
    {
        if (selectionChanged_)
            selectionChanged_();
    }

    void updateExtent()
    {
        double lastBeat = 64.0;
        for (const Track &track : song_->tracks) {
            for (const Note &note : track.notes)
                lastBeat = std::max(lastBeat, note.start + note.length + 4.0);
        }
        lastBeat = std::min(1024.0, std::ceil(lastBeat / 4.0) * 4.0);
        const int contentWidth = kKeyWidth + static_cast<int>(std::ceil(lastBeat * kBeatWidth)) + 24;
        setMinimumSize(contentWidth, kTopMargin + kPitchRows * kRowHeight + 4);
    }

    double snapBeat(double beat) const { return std::max(0.0, std::round(beat / snap_) * snap_); }
    double beatAt(int x) const { return std::max(0.0, static_cast<double>(x - kKeyWidth) / kBeatWidth); }

    int pitchAt(int y) const
    {
        const int row = std::clamp((y - kTopMargin) / kRowHeight, 0, kPitchRows - 1);
        return kHighestPitch - row;
    }

    QRect noteRect(const Note &note) const
    {
        const int x = kKeyWidth + static_cast<int>(std::lround(note.start * kBeatWidth));
        const int y = kTopMargin + (kHighestPitch - note.pitch) * kRowHeight + 2;
        const int w = std::max(12, static_cast<int>(std::lround(note.length * kBeatWidth)) - 2);
        return QRect(x + 1, y, w, kRowHeight - 4);
    }

    void drawNote(QPainter &painter, const Note &note, const QColor &color, bool selected, bool ghost = false)
    {
        const QRect rect = noteRect(note);
        QColor fill = color;
        if (ghost)
            fill.setAlpha(135);
        painter.setPen(QPen(selected ? QColor("#ffffff") : color.darker(130), selected ? 2 : 1));
        painter.setBrush(fill);
        painter.drawRoundedRect(rect, 4, 4);
        painter.setPen(QColor("#152033"));
        if (rect.width() > 42)
            painter.drawText(rect.adjusted(5, 0, -3, 0), Qt::AlignVCenter | Qt::AlignLeft, pitchName(note.pitch));
    }

    int hitNote(const QPoint &point) const
    {
        if (trackIndex_ < 0 || trackIndex_ >= static_cast<int>(song_->tracks.size()))
            return -1;
        const auto &notes = song_->tracks[static_cast<std::size_t>(trackIndex_)].notes;
        for (int i = static_cast<int>(notes.size()) - 1; i >= 0; --i) {
            if (noteRect(notes[static_cast<std::size_t>(i)]).contains(point))
                return i;
        }
        return -1;
    }

    Song *song_ = nullptr;
    int trackIndex_ = 0;
    double snap_ = kDefaultSnap;
    double playhead_ = -1.0;
    Interaction interaction_ = Interaction::None;
    bool editChanged_ = false;
    QPoint pressPoint_;
    Note draft_;
    Note originalNote_;
    int selectedNote_ = -1;
    std::function<void()> beforeEdit_;
    std::function<void()> changed_;
    std::function<void()> selectionChanged_;
};

void writeLe16(QIODevice &file, quint16 value)
{
    const quint16 little = qToLittleEndian(value);
    file.write(reinterpret_cast<const char *>(&little), 2);
}

void writeLe32(QIODevice &file, quint32 value)
{
    const quint32 little = qToLittleEndian(value);
    file.write(reinterpret_cast<const char *>(&little), 4);
}

void writeBe16(QIODevice &file, quint16 value)
{
    const quint16 big = qToBigEndian(value);
    file.write(reinterpret_cast<const char *>(&big), 2);
}

void writeBe32(QIODevice &file, quint32 value)
{
    const quint32 big = qToBigEndian(value);
    file.write(reinterpret_cast<const char *>(&big), 4);
}

void appendBe16(QByteArray &data, quint16 value)
{
    data.append(static_cast<char>((value >> 8U) & 0xffU));
    data.append(static_cast<char>(value & 0xffU));
}

void appendBe32(QByteArray &data, quint32 value)
{
    data.append(static_cast<char>((value >> 24U) & 0xffU));
    data.append(static_cast<char>((value >> 16U) & 0xffU));
    data.append(static_cast<char>((value >> 8U) & 0xffU));
    data.append(static_cast<char>(value & 0xffU));
}

void appendVariableLength(QByteArray &data, quint32 value)
{
    quint32 buffer = value & 0x7fU;
    while ((value >>= 7U) != 0U) {
        buffer <<= 8U;
        buffer |= ((value & 0x7fU) | 0x80U);
    }
    while (true) {
        data.append(static_cast<char>(buffer & 0xffU));
        if ((buffer & 0x80U) != 0U)
            buffer >>= 8U;
        else
            break;
    }
}

struct MidiEvent {
    quint32 tick = 0;
    QByteArray bytes;
    int order = 0;
};

enum class AudioExportFormat {
    WavPcm16,
    WavPcm24,
    WavFloat32,
    AiffPcm16
};

class MainWindow final : public QMainWindow {
public:
    MainWindow()
        : audio_(std::make_unique<AudioEngine>()), settings_(QStringLiteral("Lynds Corp"),
                                                              QStringLiteral("Lynds Corp Music Studio"))
    {
        setWindowTitle(QStringLiteral("Lynds Corp Music Studio"));
        resize(1450, 920);
        setMinimumSize(1080, 720);
        buildUi();
        if (song_.tracks.empty())
            addTrack(false);
        connect(&playTimer_, &QTimer::timeout, this, [this] { playbackTick(); });
        playTimer_.setTimerType(Qt::PreciseTimer);
        playTimer_.setInterval(20);
        applyStyle();
        restoreWindowState();
        restoreLastSession();
        updateTransportUi();

        if (!audio_->available())
            statusBar()->showMessage(QStringLiteral("⚠ No se pudo inicializar FluidSynth. Comprueba la instalación de libfluidsynth."));
        else if (!audio_->audioOutputAvailable())
            statusBar()->showMessage(QStringLiteral("⚠ No se pudo iniciar el audio del sistema: %1").arg(audio_->audioOutputError()));
        else if (song_.soundFontPath.isEmpty())
            statusBar()->showMessage(QStringLiteral("¡Todo listo! Carga un SoundFont para empezar 🎶"));
    }

    ~MainWindow() override { stopPlayback(false); }

protected:
    void closeEvent(QCloseEvent *event) override
    {
        if (!confirmDiscardChanges()) {
            event->ignore();
            return;
        }
        persistSession();
        settings_.setValue(QStringLiteral("windowGeometry"), saveGeometry());
        settings_.setValue(QStringLiteral("windowState"), saveState());
        QMainWindow::closeEvent(event);
    }

private:
    void buildUi()
    {
        auto *central = new QWidget(this);
        auto *root = new QVBoxLayout(central);
        root->setContentsMargins(16, 12, 16, 10);
        root->setSpacing(10);

        auto *header = new QHBoxLayout;
        auto *title = new QLabel(QStringLiteral("🎵 Lynds Corp Music Studio"));
        QFont titleFont = title->font();
        titleFont.setPointSize(20);
        titleFont.setBold(true);
        title->setFont(titleFont);
        header->addWidget(title);
        header->addSpacing(10);
        soundFontStatus_ = new QLabel(QStringLiteral("🎹 Sin SoundFont"));
        soundFontStatus_->setObjectName("mutedLabel");
        header->addWidget(soundFontStatus_, 1);

        auto *newButton = makeButton(QStringLiteral("✨ Nuevo"));
        auto *openSoundFontButton = makeButton(QStringLiteral("📂 Abrir SF2"), "primary");
        auto *openProjectButton = makeButton(QStringLiteral("📁 Abrir .lcms"));
        auto *saveButton = makeButton(QStringLiteral("💾 Guardar"));
        auto *saveAsButton = makeButton(QStringLiteral("💾 Guardar como"));
        auto *exportWavButton = makeButton(QStringLiteral("📤 Exportar…"), "success");
        auto *exportMidiButton = makeButton(QStringLiteral("🎼 MIDI"));
        undoButton_ = makeButton(QStringLiteral("↶"));
        redoButton_ = makeButton(QStringLiteral("↷"));
        undoButton_->setToolTip(QStringLiteral("Deshacer · Ctrl+Z"));
        redoButton_->setToolTip(QStringLiteral("Rehacer · Ctrl+Y / Ctrl+Shift+Z"));
        undoButton_->setEnabled(false);
        redoButton_->setEnabled(false);
        header->addWidget(newButton);
        header->addWidget(openSoundFontButton);
        header->addWidget(openProjectButton);
        header->addWidget(saveButton);
        header->addWidget(saveAsButton);
        header->addWidget(exportWavButton);
        header->addWidget(exportMidiButton);
        header->addWidget(undoButton_);
        header->addWidget(redoButton_);
        root->addLayout(header);

        auto *transport = new QHBoxLayout;
        transport->setSpacing(8);
        playPauseButton_ = makeButton(QStringLiteral("▶ Reproducir"), "success");
        auto *stopButton = makeButton(QStringLiteral("⏹ Parar"));
        auto *startButton = makeButton(QStringLiteral("⏮"));
        auto *previousBarButton = makeButton(QStringLiteral("⏪"));
        auto *nextBarButton = makeButton(QStringLiteral("⏩"));
        startButton->setToolTip(QStringLiteral("Volver al principio"));
        previousBarButton->setToolTip(QStringLiteral("Retroceder un compás"));
        nextBarButton->setToolTip(QStringLiteral("Avanzar un compás"));
        transport->addWidget(playPauseButton_);
        transport->addWidget(stopButton);
        transport->addWidget(startButton);
        transport->addWidget(previousBarButton);
        transport->addWidget(nextBarButton);
        transport->addSpacing(12);
        transport->addWidget(new QLabel(QStringLiteral("🥁 Tempo")));
        tempoSpin_ = new QSpinBox;
        tempoSpin_->setRange(30, 300);
        tempoSpin_->setValue(static_cast<int>(song_.bpm));
        tempoSpin_->setSuffix(QStringLiteral(" BPM"));
        tempoSpin_->setFixedWidth(105);
        transport->addWidget(tempoSpin_);
        loopCheck_ = new QCheckBox(QStringLiteral("🔁 Bucle"));
        loopCheck_->setChecked(song_.loop);
        transport->addWidget(loopCheck_);
        transport->addSpacing(10);
        transport->addWidget(new QLabel(QStringLiteral("🔊 Master")));
        masterVolumeSlider_ = new QSlider(Qt::Horizontal);
        masterVolumeSlider_->setRange(0, 100);
        masterVolumeSlider_->setValue(static_cast<int>(std::lround(song_.volume * 100.0)));
        masterVolumeSlider_->setFixedWidth(130);
        masterVolumeSlider_->setToolTip(QStringLiteral("Volumen general de salida"));
        transport->addWidget(masterVolumeSlider_);
        masterVolumeValue_ = new QLabel(QStringLiteral("72%"));
        masterVolumeValue_->setMinimumWidth(42);
        transport->addWidget(masterVolumeValue_);
        auto *effectsButton = makeButton(QStringLiteral("🎛️ Efectos"));
        transport->addWidget(effectsButton);
        transport->addStretch();
        snapCombo_ = new QComboBox;
        snapCombo_->addItem(QStringLiteral("🧲 Cuadrícula 1/4"), 0.25);
        snapCombo_->addItem(QStringLiteral("🧲 Cuadrícula 1/8"), 0.125);
        snapCombo_->addItem(QStringLiteral("🧲 Cuadrícula 1/16"), 0.0625);
        snapCombo_->setCurrentIndex(0);
        snapCombo_->setFixedWidth(170);
        transport->addWidget(snapCombo_);
        root->addLayout(transport);

        auto *timeline = new QHBoxLayout;
        timeline->setSpacing(8);
        positionTimeLabel_ = new QLabel(QStringLiteral("00:00.0"));
        positionTimeLabel_->setMinimumWidth(62);
        positionTimeLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        positionSlider_ = new QSlider(Qt::Horizontal);
        positionSlider_->setRange(0, 10000);
        positionSlider_->setValue(0);
        positionSlider_->setTracking(true);
        positionSlider_->setMinimumWidth(240);
        positionSlider_->setToolTip(QStringLiteral("Arrastra para buscar cualquier punto de la canción"));
        durationTimeLabel_ = new QLabel(QStringLiteral("00:08.7"));
        durationTimeLabel_->setMinimumWidth(62);
        durationTimeLabel_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        auto *timelineHint = new QLabel(QStringLiteral("⏱ Posición"));
        timelineHint->setObjectName("mutedLabel");
        timeline->addWidget(timelineHint);
        timeline->addWidget(positionTimeLabel_);
        timeline->addWidget(positionSlider_, 1);
        timeline->addWidget(durationTimeLabel_);
        root->addLayout(timeline);

        auto *splitter = new QSplitter(Qt::Horizontal);
        splitter->setChildrenCollapsible(false);

        auto *side = new QWidget;
        side->setMinimumWidth(260);
        side->setMaximumWidth(360);
        auto *sideLayout = new QVBoxLayout(side);
        sideLayout->setContentsMargins(0, 0, 8, 0);
        sideLayout->setSpacing(8);

        auto *sfGroup = new QFrame;
        sfGroup->setObjectName("panel");
        auto *sfLayout = new QVBoxLayout(sfGroup);
        sfLayout->setContentsMargins(11, 10, 11, 10);
        auto *sfTitle = new QLabel(QStringLiteral("🎹 Tu SoundFont"));
        sfTitle->setObjectName("sectionTitle");
        sfLayout->addWidget(sfTitle);
        soundFontName_ = new QLabel(QStringLiteral("Todavía no has cargado ningún SF2."));
        soundFontName_->setWordWrap(true);
        soundFontName_->setObjectName("mutedLabel");
        sfLayout->addWidget(soundFontName_);
        presetCountLabel_ = new QLabel(QStringLiteral("0 instrumentos"));
        presetCountLabel_->setObjectName("mutedLabel");
        sfLayout->addWidget(presetCountLabel_);
        auto *browsePresetsButton = makeButton(QStringLiteral("🔎 Explorar instrumentos"), "primary");
        sfLayout->addWidget(browsePresetsButton);
        sideLayout->addWidget(sfGroup);

        auto *trackHeader = new QHBoxLayout;
        auto *trackTitle = new QLabel(QStringLiteral("🎚️ Pistas"));
        trackTitle->setObjectName("sectionTitle");
        trackHeader->addWidget(trackTitle);
        trackHeader->addStretch();
        trackHeader->addWidget(new QLabel(QStringLiteral("15 máx.")));
        sideLayout->addLayout(trackHeader);
        trackList_ = new QListWidget;
        trackList_->setMinimumHeight(190);
        sideLayout->addWidget(trackList_, 1);

        auto *trackButtons = new QHBoxLayout;
        auto *addTrackButton = makeButton(QStringLiteral("➕ Añadir"), "primary");
        auto *duplicateTrackButton = makeButton(QStringLiteral("📄 Duplicar"));
        auto *removeTrackButton = makeButton(QStringLiteral("🗑️"), "danger");
        trackButtons->addWidget(addTrackButton);
        trackButtons->addWidget(duplicateTrackButton);
        trackButtons->addWidget(removeTrackButton);
        sideLayout->addLayout(trackButtons);

        auto *selectedGroup = new QFrame;
        selectedGroup->setObjectName("panel");
        auto *selectedLayout = new QVBoxLayout(selectedGroup);
        selectedLayout->setContentsMargins(11, 10, 11, 10);
        auto *selectedTitle = new QLabel(QStringLiteral("🎼 Pista seleccionada"));
        selectedTitle->setObjectName("sectionTitle");
        selectedLayout->addWidget(selectedTitle);
        trackNameLabel_ = new QLabel(QStringLiteral("Pista 1"));
        trackNameLabel_->setWordWrap(true);
        selectedLayout->addWidget(trackNameLabel_);
        instrumentNameLabel_ = new QLabel(QStringLiteral("Sin instrumento"));
        instrumentNameLabel_->setObjectName("mutedLabel");
        instrumentNameLabel_->setWordWrap(true);
        selectedLayout->addWidget(instrumentNameLabel_);
        auto *instrumentButtons = new QHBoxLayout;
        auto *chooseInstrumentButton = makeButton(QStringLiteral("🎹 Elegir"), "primary");
        auto *randomInstrumentButton = makeButton(QStringLiteral("🎲 Aleatorio"));
        instrumentButtons->addWidget(chooseInstrumentButton);
        instrumentButtons->addWidget(randomInstrumentButton);
        selectedLayout->addLayout(instrumentButtons);
        auto *renameButton = makeButton(QStringLiteral("✏️ Renombrar pista"));
        selectedLayout->addWidget(renameButton);

        addSliderRow(selectedLayout, QStringLiteral("🔊 Volumen"), 0, 127, 100, &trackVolumeSlider_, &trackVolumeValue_);
        addSliderRow(selectedLayout, QStringLiteral("↔️ Panorama"), 0, 127, 64, &trackPanSlider_, &trackPanValue_);
        addSliderRow(selectedLayout, QStringLiteral("🌊 Envío reverb"), 0, 127, 75, &trackReverbSlider_, &trackReverbValue_);
        addSliderRow(selectedLayout, QStringLiteral("✨ Envío chorus"), 0, 127, 35, &trackChorusSlider_, &trackChorusValue_);
        auto *muteSolo = new QHBoxLayout;
        muteCheck_ = new QCheckBox(QStringLiteral("🔇 Silenciar"));
        soloCheck_ = new QCheckBox(QStringLiteral("⭐ Solo"));
        muteSolo->addWidget(muteCheck_);
        muteSolo->addWidget(soloCheck_);
        selectedLayout->addLayout(muteSolo);
        sideLayout->addWidget(selectedGroup);

        auto *help = new QLabel(QStringLiteral("💡 Dibuja notas arrastrando en el piano roll. Click derecho sobre una nota para borrarla. Puedes probar cientos de instrumentos desde el explorador."));
        help->setWordWrap(true);
        help->setObjectName("tipLabel");
        sideLayout->addWidget(help);

        auto *editorPanel = new QWidget;
        auto *editorLayout = new QVBoxLayout(editorPanel);
        editorLayout->setContentsMargins(0, 0, 0, 0);
        editorLayout->setSpacing(8);
        tabs_ = new QTabWidget;
        auto *compositionPage = new QWidget;
        auto *compositionLayout = new QVBoxLayout(compositionPage);
        compositionLayout->setContentsMargins(8, 8, 8, 8);
        compositionLayout->setSpacing(7);
        auto *editorHeader = new QHBoxLayout;
        auto *editorTitle = new QLabel(QStringLiteral("🧩 Piano roll · crea tu melodía"));
        editorTitle->setObjectName("sectionTitle");
        editorHeader->addWidget(editorTitle);
        editorHeader->addStretch();
        auto *noteHelp = new QLabel(QStringLiteral("Arrastra para crear · mueve para cambiar · borde derecho para alargar"));
        noteHelp->setObjectName("mutedLabel");
        editorHeader->addWidget(noteHelp);
        compositionLayout->addLayout(editorHeader);
        roll_ = new PianoRoll(&song_);
        auto *rollScroll = new QScrollArea;
        rollScroll->setWidget(roll_);
        rollScroll->setWidgetResizable(false);
        rollScroll->setFrameShape(QFrame::NoFrame);
        rollScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        rollScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        compositionLayout->addWidget(rollScroll, 1);

        auto *noteTools = new QHBoxLayout;
        selectedNoteLabel_ = new QLabel(QStringLiteral("🎵 Ninguna nota seleccionada"));
        selectedNoteLabel_->setMinimumWidth(160);
        noteTools->addWidget(selectedNoteLabel_);
        noteTools->addWidget(new QLabel(QStringLiteral("⚡ Velocidad")));
        noteVelocitySlider_ = new QSlider(Qt::Horizontal);
        noteVelocitySlider_->setRange(1, 127);
        noteVelocitySlider_->setValue(100);
        noteVelocitySlider_->setFixedWidth(135);
        noteTools->addWidget(noteVelocitySlider_);
        noteVelocityValue_ = new QLabel(QStringLiteral("100"));
        noteVelocityValue_->setMinimumWidth(28);
        noteTools->addWidget(noteVelocityValue_);
        auto *quantizeButton = makeButton(QStringLiteral("🧲 Cuantizar"));
        auto *duplicateNoteButton = makeButton(QStringLiteral("📄 Duplicar nota"));
        auto *deleteNoteButton = makeButton(QStringLiteral("🗑️ Borrar nota"), "danger");
        noteTools->addWidget(quantizeButton);
        noteTools->addWidget(duplicateNoteButton);
        noteTools->addWidget(deleteNoteButton);
        compositionLayout->addLayout(noteTools);
        tabs_->addTab(compositionPage, QStringLiteral("🎹 Composición"));

        auto *mixerPage = new QWidget;
        auto *mixerLayout = new QVBoxLayout(mixerPage);
        mixerLayout->setContentsMargins(10, 10, 10, 10);
        auto *mixerTitle = new QLabel(QStringLiteral("🎚️ Mezclador de pistas"));
        mixerTitle->setObjectName("sectionTitle");
        mixerLayout->addWidget(mixerTitle);
        auto *mixerDescription = new QLabel(QStringLiteral("Cada pista tiene volumen, panorama, envíos de efectos, silencio y solo. Selecciona una fila para editarla en el panel izquierdo."));
        mixerDescription->setObjectName("mutedLabel");
        mixerDescription->setWordWrap(true);
        mixerLayout->addWidget(mixerDescription);
        mixerScroll_ = new QScrollArea;
        mixerScroll_->setWidgetResizable(true);
        mixerScroll_->setFrameShape(QFrame::NoFrame);
        mixerContents_ = new QWidget;
        mixerRowsLayout_ = new QVBoxLayout(mixerContents_);
        mixerRowsLayout_->setContentsMargins(0, 0, 0, 0);
        mixerRowsLayout_->setSpacing(8);
        mixerRowsLayout_->addStretch();
        mixerScroll_->setWidget(mixerContents_);
        mixerLayout->addWidget(mixerScroll_, 1);
        tabs_->addTab(mixerPage, QStringLiteral("🎛️ Mezclador"));
        editorLayout->addWidget(tabs_, 1);

        splitter->addWidget(side);
        splitter->addWidget(editorPanel);
        splitter->setStretchFactor(0, 0);
        splitter->setStretchFactor(1, 1);
        splitter->setSizes({315, 1080});
        root->addWidget(splitter, 1);

        auto *footer = new QLabel(QStringLiteral("Lynds Corp Music Studio · FluidSynth · Proyectos .lcms"));
        footer->setObjectName("mutedLabel");
        root->addWidget(footer);
        setCentralWidget(central);
        statusBar()->setSizeGripEnabled(false);

        roll_->setCallbacks([this] { beginPianoUndo(); },
                            [this] { commitPianoUndo(); markModified(); updateTransportUi(); },
                            [this] { refreshNoteInspector(); });

        connect(newButton, &QPushButton::clicked, this, [this] { newProject(); });
        connect(openSoundFontButton, &QPushButton::clicked, this, [this] { chooseSoundFont(); });
        connect(openProjectButton, &QPushButton::clicked, this, [this] { openProject(); });
        connect(saveButton, &QPushButton::clicked, this, [this] { saveProject(false); });
        connect(saveAsButton, &QPushButton::clicked, this, [this] { saveProject(true); });
        connect(exportWavButton, &QPushButton::clicked, this, [this] { exportDialog(); });
        connect(exportMidiButton, &QPushButton::clicked, this, [this] { exportMidi(); });
        connect(undoButton_, &QPushButton::clicked, this, [this] { undo(); });
        connect(redoButton_, &QPushButton::clicked, this, [this] { redo(); });
        connect(playPauseButton_, &QPushButton::clicked, this, [this] { togglePlayback(); });
        connect(stopButton, &QPushButton::clicked, this, [this] { stopPlayback(); });
        connect(startButton, &QPushButton::clicked, this, [this] { seekToBeat(0.0); });
        connect(previousBarButton, &QPushButton::clicked, this, [this] { jumpBars(-1); });
        connect(nextBarButton, &QPushButton::clicked, this, [this] { jumpBars(1); });
        connect(positionSlider_, &QSlider::valueChanged, this, [this](int value) {
            if (!updatingTransportUi_)
                seekToBeat(songLengthBeats() * static_cast<double>(value) / 10000.0);
        });
        connect(effectsButton, &QPushButton::clicked, this, [this] { showEffectsDialog(); });
        connect(browsePresetsButton, &QPushButton::clicked, this, [this] { showPresetBrowser(); });
        connect(addTrackButton, &QPushButton::clicked, this, [this] { addTrack(); });
        connect(duplicateTrackButton, &QPushButton::clicked, this, [this] { duplicateTrack(); });
        connect(removeTrackButton, &QPushButton::clicked, this, [this] { removeTrack(); });
        connect(renameButton, &QPushButton::clicked, this, [this] { renameTrack(); });
        connect(chooseInstrumentButton, &QPushButton::clicked, this, [this] { showPresetBrowser(); });
        connect(randomInstrumentButton, &QPushButton::clicked, this, [this] { randomInstrument(); });
        connect(trackList_, &QListWidget::currentRowChanged, this, [this](int row) { selectTrack(row); });
        connect(tempoSpin_, qOverload<int>(&QSpinBox::valueChanged), this, [this](int value) {
            if (static_cast<int>(std::lround(song_.bpm)) == value)
                return;
            recordUndoState(QStringLiteral("tempo"));
            const double currentBeat = currentTransportBeat();
            song_.bpm = static_cast<double>(value);
            if (playing_) {
                playbackStartBeat_ = currentBeat;
                playClock_.restart();
                lastBeat_ = currentBeat;
            }
            updateTransportUi();
            markModified();
        });
        connect(loopCheck_, &QCheckBox::toggled, this, [this](bool checked) {
            if (song_.loop == checked)
                return;
            recordUndoState(QStringLiteral("loop"));
            song_.loop = checked;
            markModified();
        });
        connect(masterVolumeSlider_, &QSlider::valueChanged, this, [this](int value) {
            if (static_cast<int>(std::lround(song_.volume * 100.0)) != value)
                recordUndoState(QStringLiteral("master-volume"));
            song_.volume = static_cast<double>(value) / 100.0;
            audio_->setGain(static_cast<float>(song_.volume));
            masterVolumeValue_->setText(QStringLiteral("%1%").arg(value));
            markModified();
        });
        connect(snapCombo_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
            if (index >= 0)
                roll_->setSnap(snapCombo_->currentData().toDouble());
        });
        connect(trackVolumeSlider_, &QSlider::valueChanged, this, [this](int value) { updateSelectedTrackValue(&Track::volume, value); });
        connect(trackPanSlider_, &QSlider::valueChanged, this, [this](int value) { updateSelectedTrackValue(&Track::pan, value); });
        connect(trackReverbSlider_, &QSlider::valueChanged, this, [this](int value) { updateSelectedTrackValue(&Track::reverbSend, value); });
        connect(trackChorusSlider_, &QSlider::valueChanged, this, [this](int value) { updateSelectedTrackValue(&Track::chorusSend, value); });
        connect(muteCheck_, &QCheckBox::toggled, this, [this](bool checked) {
            if (hasCurrentTrack() && song_.tracks[static_cast<std::size_t>(currentTrack_)].muted != checked) {
                recordUndoState(QStringLiteral("track-mute"));
                song_.tracks[static_cast<std::size_t>(currentTrack_)].muted = checked;
                applyTrackControls(); refreshTrackList(); markModified();
            }
        });
        connect(soloCheck_, &QCheckBox::toggled, this, [this](bool checked) {
            if (hasCurrentTrack() && song_.tracks[static_cast<std::size_t>(currentTrack_)].solo != checked) {
                recordUndoState(QStringLiteral("track-solo"));
                song_.tracks[static_cast<std::size_t>(currentTrack_)].solo = checked;
                applyTrackControls(); refreshTrackList(); markModified();
            }
        });
        connect(noteVelocitySlider_, &QSlider::valueChanged, this, [this](int value) {
            noteVelocityValue_->setText(QString::number(value));
            roll_->setSelectedVelocity(value);
        });
        connect(quantizeButton, &QPushButton::clicked, this, [this] { roll_->quantizeSelectedNote(); });
        connect(duplicateNoteButton, &QPushButton::clicked, this, [this] { roll_->duplicateSelectedNote(); });
        connect(deleteNoteButton, &QPushButton::clicked, this, [this] { roll_->deleteSelectedNote(); });

        auto *playShortcut = new QShortcut(QKeySequence(Qt::Key_Space), this);
        connect(playShortcut, &QShortcut::activated, this, [this] { togglePlayback(); });
        auto *saveShortcut = new QShortcut(QKeySequence::Save, this);
        connect(saveShortcut, &QShortcut::activated, this, [this] { saveProject(false); });
        auto *openShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+O")), this);
        connect(openShortcut, &QShortcut::activated, this, [this] { chooseSoundFont(); });
        auto *newShortcut = new QShortcut(QKeySequence::New, this);
        connect(newShortcut, &QShortcut::activated, this, [this] { newProject(); });
        auto *openProjectShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+O")), this);
        connect(openProjectShortcut, &QShortcut::activated, this, [this] { openProject(); });
        auto *saveAsShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+S")), this);
        connect(saveAsShortcut, &QShortcut::activated, this, [this] { saveProject(true); });
        auto *exportShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+E")), this);
        connect(exportShortcut, &QShortcut::activated, this, [this] { exportDialog(); });
        auto *undoShortcut = new QShortcut(QKeySequence::Undo, this);
        connect(undoShortcut, &QShortcut::activated, this, [this] { undo(); });
        auto *redoAlternativeShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+Z")), this);
        connect(redoAlternativeShortcut, &QShortcut::activated, this, [this] { redo(); });
        auto *redoYShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Y")), this);
        connect(redoYShortcut, &QShortcut::activated, this, [this] { redo(); });
    }

    void addSliderRow(QVBoxLayout *layout, const QString &name, int min, int max, int value,
                      QSlider **sliderOut, QLabel **valueOut)
    {
        auto *row = new QHBoxLayout;
        auto *label = new QLabel(name);
        label->setMinimumWidth(112);
        auto *slider = new QSlider(Qt::Horizontal);
        slider->setRange(min, max);
        slider->setValue(value);
        auto *number = new QLabel(QString::number(value));
        number->setMinimumWidth(28);
        row->addWidget(label);
        row->addWidget(slider, 1);
        row->addWidget(number);
        layout->addLayout(row);
        *sliderOut = slider;
        *valueOut = number;
        connect(slider, &QSlider::valueChanged, number, [number](int current) {
            number->setText(QString::number(current));
        });
    }

    QPushButton *makeButton(const QString &text, const QString &kind = QString())
    {
        auto *button = new QPushButton(text);
        button->setMinimumHeight(36);
        button->setCursor(Qt::PointingHandCursor);
        if (!kind.isEmpty())
            button->setProperty("kind", kind);
        return button;
    }

    void applyStyle()
    {
        setStyleSheet(R"(
            QWidget { background: #111722; color: #e8edf5; font-family: "Noto Sans", "DejaVu Sans", sans-serif; font-size: 10pt; }
            QMainWindow, QStatusBar { background: #111722; }
            QLabel#mutedLabel { color: #8694aa; }
            QLabel#sectionTitle { color: #dce6f6; font-size: 11pt; font-weight: 700; }
            QLabel#tipLabel { background: #202b3d; color: #c4d2e7; border: 1px solid #33425a; border-radius: 12px; padding: 11px; }
            QFrame#panel { background: #192333; border: 1px solid #2e4059; border-radius: 12px; }
            QPushButton { background: #283447; color: #edf3fb; border: 1px solid #394a63; border-radius: 9px; padding: 6px 10px; font-weight: 600; }
            QPushButton:hover { border: 1px solid #8db4ff; background: #33445d; }
            QPushButton:pressed { background: #1b2637; }
            QPushButton[kind="primary"] { background: #315d9e; border-color: #4678c2; }
            QPushButton[kind="primary"]:hover { background: #3a6db3; border-color: #a4c7ff; }
            QPushButton[kind="success"] { background: #246c58; border-color: #358c72; }
            QPushButton[kind="success"]:hover { background: #2b8068; border-color: #8de0c2; }
            QPushButton[kind="danger"] { background: #653846; border-color: #865064; }
            QPushButton[kind="danger"]:hover { background: #7a4052; border-color: #f0a2b3; }
            QListWidget, QComboBox, QSpinBox, QLineEdit { background: #1b2432; border: 1px solid #35445a; border-radius: 8px; padding: 7px; selection-background-color: #315d9e; }
            QListWidget::item { padding: 8px 7px; border-radius: 6px; }
            QListWidget::item:selected { background: #2c4770; }
            QComboBox QAbstractItemView { background: #202b3c; selection-background-color: #315d9e; border: 1px solid #435570; }
            QScrollArea { background: #171d29; border: 1px solid #2e3b50; border-radius: 10px; }
            QScrollBar:vertical { background: #192231; width: 13px; margin: 2px; }
            QScrollBar::handle:vertical { background: #465773; border-radius: 6px; min-height: 28px; }
            QScrollBar:horizontal { background: #192231; height: 13px; margin: 2px; }
            QScrollBar::handle:horizontal { background: #465773; border-radius: 6px; min-width: 28px; }
            QSplitter::handle { background: #273448; width: 3px; }
            QTabWidget::pane { border: 1px solid #2e3b50; border-radius: 9px; }
            QTabBar::tab { background: #1b2432; border: 1px solid #35445a; padding: 8px 15px; margin-right: 4px; border-top-left-radius: 8px; border-top-right-radius: 8px; }
            QTabBar::tab:selected { background: #2b3c55; border-color: #6386b8; }
            QStatusBar { color: #aab8cb; }
            QCheckBox { spacing: 7px; }
            QCheckBox::indicator { width: 17px; height: 17px; }
            QCheckBox::indicator:unchecked { border: 1px solid #52647e; border-radius: 5px; background: #1b2432; }
            QCheckBox::indicator:checked { border: 1px solid #6fa7fa; border-radius: 5px; background: #3974bd; }
            QSlider::groove:horizontal { border: none; height: 5px; background: #29374b; border-radius: 2px; }
            QSlider::handle:horizontal { background: #8db4ff; border: 1px solid #a9c8f6; width: 13px; margin: -5px 0; border-radius: 6px; }
        )");
    }

    bool hasCurrentTrack() const
    {
        return currentTrack_ >= 0 && currentTrack_ < static_cast<int>(song_.tracks.size());
    }

    void updateUndoButtons()
    {
        if (undoButton_)
            undoButton_->setEnabled(!undoHistory_.empty());
        if (redoButton_)
            redoButton_->setEnabled(!redoHistory_.empty());
    }

    void pushUndoSnapshot(Song snapshot, const QString &mergeKey)
    {
        const bool merge = !mergeKey.isEmpty() && lastUndoMergeKey_ == mergeKey &&
                           undoMergeClock_.isValid() && undoMergeClock_.elapsed() < 700;
        if (!merge) {
            undoHistory_.push_back(std::move(snapshot));
            constexpr std::size_t maximumHistory = 80;
            if (undoHistory_.size() > maximumHistory)
                undoHistory_.erase(undoHistory_.begin());
            redoHistory_.clear();
        }
        lastUndoMergeKey_ = mergeKey;
        undoMergeClock_.restart();
        updateUndoButtons();
    }

    void recordUndoState(const QString &mergeKey = QString())
    {
        pendingPianoUndo_.reset();
        const bool merge = !mergeKey.isEmpty() && lastUndoMergeKey_ == mergeKey &&
                           undoMergeClock_.isValid() && undoMergeClock_.elapsed() < 700;
        if (merge) {
            undoMergeClock_.restart();
            return;
        }
        pushUndoSnapshot(song_, mergeKey);
    }

    void beginPianoUndo()
    {
        if (!pendingPianoUndo_)
            pendingPianoUndo_ = std::make_unique<Song>(song_);
    }

    void commitPianoUndo()
    {
        if (!pendingPianoUndo_)
            return;
        Song snapshot = std::move(*pendingPianoUndo_);
        pendingPianoUndo_.reset();
        pushUndoSnapshot(std::move(snapshot), QStringLiteral("piano-roll"));
    }

    void clearUndoHistory()
    {
        undoHistory_.clear();
        redoHistory_.clear();
        pendingPianoUndo_.reset();
        lastUndoMergeKey_.clear();
        updateUndoButtons();
    }

    void refreshAfterHistoryChange()
    {
        pendingPianoUndo_.reset();
        if (audioSoundFontPath_ != song_.soundFontPath) {
            if (!song_.soundFontPath.isEmpty() && QFileInfo::exists(song_.soundFontPath)) {
                QString error;
                if (audio_->loadSoundFont(song_.soundFontPath, &error)) {
                    audioSoundFontPath_ = song_.soundFontPath;
                    presets_ = audio_->presets();
                } else {
                    statusBar()->showMessage(QStringLiteral("⚠ No se pudo restaurar el SoundFont: %1").arg(error), 5000);
                }
            } else {
                audio_->unloadSoundFont();
                audioSoundFontPath_.clear();
                presets_.clear();
            }
            updateSoundFontInfo();
        }
        updateSongControls();
        currentTrack_ = std::clamp(currentTrack_, 0, static_cast<int>(song_.tracks.size()) - 1);
        refreshTrackList();
        applyTrackPrograms();
        roll_->refresh();
        refreshNoteInspector();
        markModified();
        updateUndoButtons();
    }

    void undo()
    {
        if (undoHistory_.empty()) {
            statusBar()->showMessage(QStringLiteral("No hay acciones que deshacer."), 1800);
            return;
        }
        if (playing_)
            togglePlayback();
        redoHistory_.push_back(song_);
        song_ = std::move(undoHistory_.back());
        undoHistory_.pop_back();
        lastUndoMergeKey_.clear();
        refreshAfterHistoryChange();
        statusBar()->showMessage(QStringLiteral("↶ Cambio deshecho."), 1800);
    }

    void redo()
    {
        if (redoHistory_.empty()) {
            statusBar()->showMessage(QStringLiteral("No hay acciones que rehacer."), 1800);
            return;
        }
        if (playing_)
            togglePlayback();
        undoHistory_.push_back(song_);
        song_ = std::move(redoHistory_.back());
        redoHistory_.pop_back();
        lastUndoMergeKey_.clear();
        refreshAfterHistoryChange();
        statusBar()->showMessage(QStringLiteral("↷ Cambio rehecho."), 1800);
    }

    void markModified()
    {
        modified_ = true;
        updateWindowTitle();
    }

    void updateWindowTitle()
    {
        QString label = QStringLiteral("Lynds Corp Music Studio");
        if (!projectPath_.isEmpty())
            label += QStringLiteral(" — %1").arg(QFileInfo(projectPath_).fileName());
        if (modified_)
            label += QStringLiteral(" *");
        setWindowTitle(label);
    }

    void refreshTrackList()
    {
        const int previous = trackList_->currentRow();
        trackList_->blockSignals(true);
        trackList_->clear();
        for (std::size_t i = 0; i < song_.tracks.size(); ++i) {
            const Track &track = song_.tracks[i];
            QString flags;
            if (track.muted)
                flags += QStringLiteral(" 🔇");
            if (track.solo)
                flags += QStringLiteral(" ⭐");
            auto *item = new QListWidgetItem(QStringLiteral("🎵  %1%2").arg(track.name, flags), trackList_);
            item->setForeground(track.color);
            item->setToolTip(QStringLiteral("Canal %1 · Banco %2 · Programa %3 · %4 notas")
                                 .arg(channelForTrack(i) + 1).arg(track.bank).arg(track.preset).arg(track.notes.size()));
        }
        const int row = song_.tracks.empty() ? -1 : std::clamp(previous, 0, static_cast<int>(song_.tracks.size()) - 1);
        trackList_->setCurrentRow(row);
        trackList_->blockSignals(false);
        selectTrack(row);
        refreshMixer();
        updateTransportUi();
    }

    void addTrack(bool modified = true)
    {
        if (song_.tracks.size() >= static_cast<std::size_t>(kMaximumTracks)) {
            QMessageBox::information(this, QStringLiteral("Límite de pistas"),
                                     QStringLiteral("Este proyecto admite hasta 15 pistas independientes."));
            return;
        }
        if (modified)
            recordUndoState(QStringLiteral("tracks"));
        Track track;
        track.name = QStringLiteral("Pista %1").arg(song_.tracks.size() + 1);
        track.color = trackColor(song_.tracks.size());
        if (!presets_.empty()) {
            track.bank = presets_.front().bank;
            track.preset = presets_.front().preset;
        }
        song_.tracks.push_back(track);
        const int newIndex = static_cast<int>(song_.tracks.size()) - 1;
        refreshTrackList();
        trackList_->setCurrentRow(newIndex);
        applyTrackPrograms();
        if (modified)
            markModified();
        statusBar()->showMessage(QStringLiteral("➕ Pista añadida."), 2200);
    }

    void duplicateTrack()
    {
        if (!hasCurrentTrack())
            return;
        if (song_.tracks.size() >= static_cast<std::size_t>(kMaximumTracks)) {
            QMessageBox::information(this, QStringLiteral("Límite de pistas"), QStringLiteral("No caben más pistas."));
            return;
        }
        recordUndoState(QStringLiteral("tracks"));
        Track copy = song_.tracks[static_cast<std::size_t>(currentTrack_)];
        copy.name += QStringLiteral(" (copia)");
        copy.color = trackColor(song_.tracks.size());
        copy.muted = false;
        copy.solo = false;
        song_.tracks.push_back(copy);
        const int row = static_cast<int>(song_.tracks.size()) - 1;
        refreshTrackList();
        trackList_->setCurrentRow(row);
        applyTrackPrograms();
        markModified();
    }

    void removeTrack()
    {
        if (!hasCurrentTrack())
            return;
        if (song_.tracks.size() == 1) {
            QMessageBox::information(this, QStringLiteral("Necesitas una pista"),
                                     QStringLiteral("El proyecto debe conservar al menos una pista."));
            return;
        }
        recordUndoState(QStringLiteral("tracks"));
        audio_->allSoundsOff();
        song_.tracks.erase(song_.tracks.begin() + currentTrack_);
        refreshTrackList();
        applyTrackPrograms();
        markModified();
    }

    void renameTrack()
    {
        if (!hasCurrentTrack())
            return;
        Track &track = song_.tracks[static_cast<std::size_t>(currentTrack_)];
        bool accepted = false;
        const QString name = QInputDialog::getText(this, QStringLiteral("Nombre de pista"),
                                                    QStringLiteral("¿Cómo quieres llamar a esta pista?"),
                                                    QLineEdit::Normal, track.name, &accepted).trimmed();
        if (accepted && !name.isEmpty() && name != track.name) {
            recordUndoState(QStringLiteral("track-name"));
            track.name = name;
            refreshTrackList();
            trackList_->setCurrentRow(currentTrack_);
            markModified();
        }
    }

    void selectTrack(int row)
    {
        currentTrack_ = row;
        roll_->setTrackIndex(row);
        const bool valid = hasCurrentTrack();
        trackNameLabel_->setText(valid ? song_.tracks[static_cast<std::size_t>(row)].name : QStringLiteral("Ninguna"));
        const Track *track = valid ? &song_.tracks[static_cast<std::size_t>(row)] : nullptr;
        if (track) {
            const auto found = std::find_if(presets_.begin(), presets_.end(), [track](const PresetInfo &preset) {
                return preset.bank == track->bank && preset.preset == track->preset;
            });
            instrumentNameLabel_->setText(found == presets_.end()
                                               ? QStringLiteral("Banco %1 · Programa %2").arg(track->bank).arg(track->preset)
                                               : QStringLiteral("%1 · Banco %2 · Programa %3").arg(found->name).arg(found->bank).arg(found->preset));
            setSliderSilently(trackVolumeSlider_, track->volume);
            setSliderSilently(trackPanSlider_, track->pan);
            setSliderSilently(trackReverbSlider_, track->reverbSend);
            setSliderSilently(trackChorusSlider_, track->chorusSend);
            muteCheck_->blockSignals(true);
            soloCheck_->blockSignals(true);
            muteCheck_->setChecked(track->muted);
            soloCheck_->setChecked(track->solo);
            muteCheck_->blockSignals(false);
            soloCheck_->blockSignals(false);
        } else {
            instrumentNameLabel_->setText(QStringLiteral("Sin instrumento"));
        }
        const QList<QWidget *> controls = {trackVolumeSlider_, trackPanSlider_, trackReverbSlider_,
                                           trackChorusSlider_, muteCheck_, soloCheck_};
        for (QWidget *widget : controls) {
            if (widget)
                widget->setEnabled(valid);
        }
        refreshNoteInspector();
        roll_->refresh();
    }

    void setSliderSilently(QSlider *slider, int value)
    {
        slider->blockSignals(true);
        slider->setValue(value);
        slider->blockSignals(false);
    }

    void updateSelectedTrackValue(int Track::*member, int value)
    {
        if (!hasCurrentTrack())
            return;
        if (song_.tracks[static_cast<std::size_t>(currentTrack_)].*member == value)
            return;
        recordUndoState(QStringLiteral("track-controls"));
        song_.tracks[static_cast<std::size_t>(currentTrack_)].*member = value;
        applyTrackControls();
        refreshMixer();
        markModified();
    }

    void applyTrackControls()
    {
        for (std::size_t i = 0; i < song_.tracks.size(); ++i)
            audio_->applyTrackSettings(channelForTrack(i), song_.tracks[i], trackIsAudible(song_, i));
    }

    void applyTrackPrograms()
    {
        for (std::size_t i = 0; i < song_.tracks.size(); ++i)
            audio_->applyTrack(channelForTrack(i), song_.tracks[i], trackIsAudible(song_, i));
    }

    void changeTrackInstrument(int bank, int preset)
    {
        if (!hasCurrentTrack())
            return;
        Track &track = song_.tracks[static_cast<std::size_t>(currentTrack_)];
        if (track.bank == bank && track.preset == preset)
            return;
        recordUndoState(QStringLiteral("track-instrument"));
        track.bank = bank;
        track.preset = preset;
        audio_->applyTrack(channelForTrack(static_cast<std::size_t>(currentTrack_)), track,
                           trackIsAudible(song_, static_cast<std::size_t>(currentTrack_)));
        selectTrack(currentTrack_);
        refreshTrackList();
        markModified();
        statusBar()->showMessage(QStringLiteral("🎹 Instrumento aplicado a %1").arg(track.name), 2500);
    }

    void randomInstrument()
    {
        if (!hasCurrentTrack() || presets_.empty()) {
            showPresetBrowser();
            return;
        }
        const int index = QRandomGenerator::global()->bounded(static_cast<int>(presets_.size()));
        const PresetInfo &preset = presets_[static_cast<std::size_t>(index)];
        changeTrackInstrument(preset.bank, preset.preset);
    }

    void refreshMixer()
    {
        if (!mixerRowsLayout_)
            return;
        while (QLayoutItem *item = mixerRowsLayout_->takeAt(0)) {
            if (QWidget *widget = item->widget()) {
                widget->hide();
                widget->deleteLater();
            }
            delete item;
        }
        for (std::size_t i = 0; i < song_.tracks.size(); ++i) {
            const Track &track = song_.tracks[i];
            auto *row = new QFrame;
            row->setObjectName("panel");
            auto *layout = new QHBoxLayout(row);
            layout->setContentsMargins(12, 8, 12, 8);
            auto *name = new QPushButton(QStringLiteral("%1  ·  %2").arg(track.name).arg(i + 1));
            name->setFlat(true);
            name->setMinimumWidth(145);
            name->setCursor(Qt::PointingHandCursor);
            name->setStyleSheet(QStringLiteral("QPushButton { text-align: left; color: %1; border: none; background: transparent; font-weight: 700; } QPushButton:hover { background: #2b3c55; border: none; }").arg(track.color.name()));
            layout->addWidget(name);
            auto *instrument = new QLabel(QStringLiteral("B%1 / P%2").arg(track.bank).arg(track.preset));
            instrument->setMinimumWidth(85);
            instrument->setObjectName("mutedLabel");
            layout->addWidget(instrument);
            auto *volume = new QSlider(Qt::Horizontal);
            volume->setRange(0, 127);
            volume->setValue(track.volume);
            volume->setToolTip(QStringLiteral("Volumen"));
            layout->addWidget(new QLabel(QStringLiteral("🔊")));
            layout->addWidget(volume, 1);
            auto *pan = new QSlider(Qt::Horizontal);
            pan->setRange(0, 127);
            pan->setValue(track.pan);
            pan->setToolTip(QStringLiteral("Panorama: izquierda ↔ derecha"));
            pan->setMaximumWidth(105);
            layout->addWidget(new QLabel(QStringLiteral("↔")));
            layout->addWidget(pan);
            auto *mute = new QCheckBox(QStringLiteral("M"));
            mute->setToolTip(QStringLiteral("Silenciar pista"));
            mute->setChecked(track.muted);
            auto *solo = new QCheckBox(QStringLiteral("S"));
            solo->setToolTip(QStringLiteral("Solo"));
            solo->setChecked(track.solo);
            layout->addWidget(mute);
            layout->addWidget(solo);
            const int rowIndex = static_cast<int>(i);
            connect(name, &QPushButton::clicked, this, [this, rowIndex] { trackList_->setCurrentRow(rowIndex); });
            connect(volume, &QSlider::valueChanged, this, [this, rowIndex](int value) {
                if (rowIndex < static_cast<int>(song_.tracks.size()) && song_.tracks[static_cast<std::size_t>(rowIndex)].volume != value) {
                    recordUndoState(QStringLiteral("mixer-volume-%1").arg(rowIndex));
                    song_.tracks[static_cast<std::size_t>(rowIndex)].volume = value;
                    if (rowIndex == currentTrack_) setSliderSilently(trackVolumeSlider_, value);
                    applyTrackControls(); markModified();
                }
            });
            connect(pan, &QSlider::valueChanged, this, [this, rowIndex](int value) {
                if (rowIndex < static_cast<int>(song_.tracks.size()) && song_.tracks[static_cast<std::size_t>(rowIndex)].pan != value) {
                    recordUndoState(QStringLiteral("mixer-pan-%1").arg(rowIndex));
                    song_.tracks[static_cast<std::size_t>(rowIndex)].pan = value;
                    if (rowIndex == currentTrack_) setSliderSilently(trackPanSlider_, value);
                    applyTrackControls(); markModified();
                }
            });
            connect(mute, &QCheckBox::toggled, this, [this, rowIndex](bool checked) {
                if (rowIndex < static_cast<int>(song_.tracks.size()) && song_.tracks[static_cast<std::size_t>(rowIndex)].muted != checked) {
                    recordUndoState(QStringLiteral("mixer-mute-%1").arg(rowIndex));
                    song_.tracks[static_cast<std::size_t>(rowIndex)].muted = checked;
                    if (rowIndex == currentTrack_) { muteCheck_->blockSignals(true); muteCheck_->setChecked(checked); muteCheck_->blockSignals(false); }
                    applyTrackControls(); refreshTrackList(); markModified();
                }
            });
            connect(solo, &QCheckBox::toggled, this, [this, rowIndex](bool checked) {
                if (rowIndex < static_cast<int>(song_.tracks.size()) && song_.tracks[static_cast<std::size_t>(rowIndex)].solo != checked) {
                    recordUndoState(QStringLiteral("mixer-solo-%1").arg(rowIndex));
                    song_.tracks[static_cast<std::size_t>(rowIndex)].solo = checked;
                    if (rowIndex == currentTrack_) { soloCheck_->blockSignals(true); soloCheck_->setChecked(checked); soloCheck_->blockSignals(false); }
                    applyTrackControls(); refreshTrackList(); markModified();
                }
            });
            row->setCursor(Qt::PointingHandCursor);
            row->setToolTip(QStringLiteral("Selecciona esta pista desde la lista de la izquierda para editar todos sus controles."));
            mixerRowsLayout_->addWidget(row);
        }
        mixerRowsLayout_->addStretch();
    }

    void refreshNoteInspector()
    {
        const int index = roll_->selectedNoteIndex();
        if (!hasCurrentTrack() || index < 0 || index >= static_cast<int>(song_.tracks[static_cast<std::size_t>(currentTrack_)].notes.size())) {
            selectedNoteLabel_->setText(QStringLiteral("🎵 Ninguna nota seleccionada"));
            noteVelocitySlider_->setEnabled(false);
            noteVelocityValue_->setEnabled(false);
            noteVelocitySlider_->blockSignals(true);
            noteVelocitySlider_->setValue(100);
            noteVelocitySlider_->blockSignals(false);
            noteVelocityValue_->setText(QStringLiteral("100"));
            return;
        }
        const Note &note = song_.tracks[static_cast<std::size_t>(currentTrack_)].notes[static_cast<std::size_t>(index)];
        selectedNoteLabel_->setText(QStringLiteral("🎵 %1 · %2 beats").arg(pitchName(note.pitch)).arg(note.length, 0, 'f', 2));
        noteVelocitySlider_->setEnabled(true);
        noteVelocityValue_->setEnabled(true);
        noteVelocitySlider_->blockSignals(true);
        noteVelocitySlider_->setValue(note.velocity);
        noteVelocitySlider_->blockSignals(false);
        noteVelocityValue_->setText(QString::number(note.velocity));
    }

    void showPresetBrowser()
    {
        if (presets_.empty()) {
            QMessageBox::information(this, QStringLiteral("Carga un SoundFont"),
                                     QStringLiteral("Abre primero un archivo .sf2 para explorar y probar sus instrumentos."));
            return;
        }

        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("🔎 Explorador de SoundFont"));
        dialog.resize(780, 650);
        auto *layout = new QVBoxLayout(&dialog);
        auto *intro = new QLabel(QStringLiteral("Busca entre todos los presets del SoundFont, escúchalos con el pequeño teclado y aplícalos a la pista seleccionada."));
        intro->setWordWrap(true);
        intro->setObjectName("mutedLabel");
        layout->addWidget(intro);
        auto *search = new QLineEdit;
        search->setPlaceholderText(QStringLiteral("🔍 Buscar por instrumento, banco o número de programa…"));
        layout->addWidget(search);
        auto *list = new QListWidget;
        list->setMinimumHeight(300);
        layout->addWidget(list, 1);
        auto *selectedPreset = new QLabel(QStringLiteral("Selecciona un instrumento para escucharlo."));
        selectedPreset->setObjectName("sectionTitle");
        layout->addWidget(selectedPreset);
        auto *keyboardLabel = new QLabel(QStringLiteral("🎹 Teclado de prueba · mantén pulsadas las teclas"));
        keyboardLabel->setObjectName("mutedLabel");
        layout->addWidget(keyboardLabel);
        auto *keys = new QHBoxLayout;
        const int pitches[] = {60, 62, 64, 65, 67, 69, 71, 72};
        const QString names[] = {QStringLiteral("Do"), QStringLiteral("Re"), QStringLiteral("Mi"), QStringLiteral("Fa"),
                                 QStringLiteral("Sol"), QStringLiteral("La"), QStringLiteral("Si"), QStringLiteral("Do+")};
        for (int i = 0; i < 8; ++i) {
            auto *key = new QPushButton(names[i]);
            key->setMinimumHeight(58);
            key->setStyleSheet(QStringLiteral("QPushButton { background: #e7edf5; color: #243248; border: 1px solid #aab7ca; border-radius: 7px; font-weight: 700; } QPushButton:pressed { background: #8db4ff; }") );
            keys->addWidget(key);
            const int previewPitch = pitches[i];
            connect(key, &QPushButton::pressed, &dialog, [this, previewPitch] { audio_->noteOn(kPreviewChannel, previewPitch, 100); });
            connect(key, &QPushButton::released, &dialog, [this, previewPitch] { audio_->noteOff(kPreviewChannel, previewPitch); });
        }
        layout->addLayout(keys);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
        auto *apply = buttons->addButton(QStringLiteral("✅ Usar en pista"), QDialogButtonBox::AcceptRole);
        apply->setProperty("kind", "primary");
        layout->addWidget(buttons);

        auto refill = [this, list, selectedPreset, search]() {
            list->clear();
            const QString needle = search->text().trimmed().toCaseFolded();
            for (std::size_t i = 0; i < presets_.size(); ++i) {
                const PresetInfo &preset = presets_[i];
                const QString label = QStringLiteral("%1   ·   Banco %2   ·   Programa %3")
                                          .arg(preset.name).arg(preset.bank).arg(preset.preset);
                if (!needle.isEmpty() && !label.toCaseFolded().contains(needle))
                    continue;
                auto *item = new QListWidgetItem(label, list);
                item->setData(Qt::UserRole, static_cast<int>(i));
            }
            if (list->count() > 0)
                list->setCurrentRow(0);
            else
                selectedPreset->setText(QStringLiteral("No se encontraron instrumentos."));
        };
        connect(search, &QLineEdit::textChanged, &dialog, [refill] { refill(); });
        connect(list, &QListWidget::currentRowChanged, &dialog, [this, list, selectedPreset](int row) {
            if (row < 0)
                return;
            const int index = list->currentItem()->data(Qt::UserRole).toInt();
            if (index < 0 || index >= static_cast<int>(presets_.size()))
                return;
            const PresetInfo &preset = presets_[static_cast<std::size_t>(index)];
            selectedPreset->setText(QStringLiteral("%1 · Banco %2 · Programa %3")
                                        .arg(preset.name).arg(preset.bank).arg(preset.preset));
            audio_->selectProgram(kPreviewChannel, preset.bank, preset.preset);
            audio_->allSoundsOff(kPreviewChannel);
        });
        connect(list, &QListWidget::itemDoubleClicked, &dialog, [&dialog] { dialog.accept(); });
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        connect(apply, &QPushButton::clicked, &dialog, &QDialog::accept);
        refill();
        const int result = dialog.exec();
        audio_->allSoundsOff(kPreviewChannel);
        if (result == QDialog::Accepted && list->currentItem()) {
            const int index = list->currentItem()->data(Qt::UserRole).toInt();
            if (index >= 0 && index < static_cast<int>(presets_.size())) {
                const PresetInfo &preset = presets_[static_cast<std::size_t>(index)];
                changeTrackInstrument(preset.bank, preset.preset);
            }
        }
    }

    void showEffectsDialog()
    {
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("🎛️ Efectos globales"));
        dialog.setMinimumWidth(520);
        auto *layout = new QVBoxLayout(&dialog);
        auto *description = new QLabel(QStringLiteral("Ajusta el ambiente del SoundFont. Los cambios se escuchan inmediatamente y se guardan dentro del proyecto .lcms."));
        description->setWordWrap(true);
        description->setObjectName("mutedLabel");
        layout->addWidget(description);

        auto *reverbGroup = new QFrame;
        reverbGroup->setObjectName("panel");
        auto *reverbLayout = new QVBoxLayout(reverbGroup);
        auto *reverbEnabled = new QCheckBox(QStringLiteral("🌊 Activar reverb (espacio y profundidad)"));
        reverbEnabled->setChecked(song_.effects.reverbEnabled);
        reverbLayout->addWidget(reverbEnabled);
        QSlider *room = nullptr, *damping = nullptr, *width = nullptr, *reverbLevel = nullptr;
        QLabel *roomValue = nullptr, *dampingValue = nullptr, *widthValue = nullptr, *reverbLevelValue = nullptr;
        addSliderRow(reverbLayout, QStringLiteral("Tamaño de sala"), 0, 100, static_cast<int>(song_.effects.reverbRoom * 100.0), &room, &roomValue);
        addSliderRow(reverbLayout, QStringLiteral("Absorción"), 0, 100, static_cast<int>(song_.effects.reverbDamping * 100.0), &damping, &dampingValue);
        addSliderRow(reverbLayout, QStringLiteral("Anchura estéreo"), 0, 100, static_cast<int>(song_.effects.reverbWidth), &width, &widthValue);
        addSliderRow(reverbLayout, QStringLiteral("Cantidad"), 0, 100, static_cast<int>(song_.effects.reverbLevel * 100.0), &reverbLevel, &reverbLevelValue);
        layout->addWidget(reverbGroup);

        auto *chorusGroup = new QFrame;
        chorusGroup->setObjectName("panel");
        auto *chorusLayout = new QVBoxLayout(chorusGroup);
        auto *chorusEnabled = new QCheckBox(QStringLiteral("✨ Activar chorus (anchura y movimiento)"));
        chorusEnabled->setChecked(song_.effects.chorusEnabled);
        chorusLayout->addWidget(chorusEnabled);
        QSlider *voices = nullptr, *chorusLevel = nullptr, *speed = nullptr, *depth = nullptr;
        QLabel *voicesValue = nullptr, *chorusLevelValue = nullptr, *speedValue = nullptr, *depthValue = nullptr;
        addSliderRow(chorusLayout, QStringLiteral("Voces"), 0, 8, song_.effects.chorusVoices, &voices, &voicesValue);
        addSliderRow(chorusLayout, QStringLiteral("Cantidad"), 0, 100, static_cast<int>(song_.effects.chorusLevel * 100.0), &chorusLevel, &chorusLevelValue);
        addSliderRow(chorusLayout, QStringLiteral("Velocidad"), 10, 500, static_cast<int>(song_.effects.chorusSpeed * 100.0), &speed, &speedValue);
        addSliderRow(chorusLayout, QStringLiteral("Profundidad"), 0, 210, static_cast<int>(song_.effects.chorusDepth * 10.0), &depth, &depthValue);
        layout->addWidget(chorusGroup);

        bool effectsUndoRecorded = false;
        auto apply = [this, reverbEnabled, room, damping, width, reverbLevel,
                      chorusEnabled, voices, chorusLevel, speed, depth, &effectsUndoRecorded]() {
            if (!effectsUndoRecorded) {
                recordUndoState(QStringLiteral("effects"));
                effectsUndoRecorded = true;
            }
            song_.effects.reverbEnabled = reverbEnabled->isChecked();
            song_.effects.reverbRoom = static_cast<double>(room->value()) / 100.0;
            song_.effects.reverbDamping = static_cast<double>(damping->value()) / 100.0;
            song_.effects.reverbWidth = static_cast<double>(width->value());
            song_.effects.reverbLevel = static_cast<double>(reverbLevel->value()) / 100.0;
            song_.effects.chorusEnabled = chorusEnabled->isChecked();
            song_.effects.chorusVoices = voices->value();
            song_.effects.chorusLevel = static_cast<double>(chorusLevel->value()) / 100.0;
            song_.effects.chorusSpeed = static_cast<double>(speed->value()) / 100.0;
            song_.effects.chorusDepth = static_cast<double>(depth->value()) / 10.0;
            audio_->applyEffects(song_.effects);
            markModified();
        };
        connect(reverbEnabled, &QCheckBox::toggled, &dialog, [apply](bool) { apply(); });
        connect(chorusEnabled, &QCheckBox::toggled, &dialog, [apply](bool) { apply(); });
        for (QSlider *slider : {room, damping, width, reverbLevel, voices, chorusLevel, speed, depth})
            connect(slider, &QSlider::valueChanged, &dialog, [apply](int) { apply(); });
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::accept);
        layout->addWidget(buttons);
        dialog.exec();
    }

    void chooseSoundFont()
    {
        const QString start = settings_.value(QStringLiteral("lastSoundFontPath")).toString();
        const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Abrir SoundFont"), start,
                                                          QStringLiteral("SoundFonts (*.sf2 *.sf3);;Todos los archivos (*)"));
        if (path.isEmpty())
            return;
        loadSoundFont(path, true);
    }

    bool loadSoundFont(const QString &path, bool showMessages)
    {
        if (!QFileInfo::exists(path)) {
            if (showMessages)
                QMessageBox::warning(this, QStringLiteral("SoundFont no encontrado"),
                                     QStringLiteral("No existe este archivo:\n%1").arg(path));
            return false;
        }
        QString error;
        if (playing_)
            stopPlayback(false);
        if (!audio_->loadSoundFont(path, &error)) {
            if (showMessages)
                QMessageBox::critical(this, QStringLiteral("No se pudo cargar el SoundFont"), error);
            return false;
        }
        QString canonicalPath = QFileInfo(path).canonicalFilePath();
        if (canonicalPath.isEmpty())
            canonicalPath = QFileInfo(path).absoluteFilePath();
        if (showMessages && canonicalPath != song_.soundFontPath)
            recordUndoState(QStringLiteral("soundfont"));
        song_.soundFontPath = canonicalPath;
        audioSoundFontPath_ = canonicalPath;
        presets_ = audio_->presets();
        for (Track &track : song_.tracks) {
            const auto match = std::find_if(presets_.begin(), presets_.end(), [&track](const PresetInfo &preset) {
                return preset.bank == track.bank && preset.preset == track.preset;
            });
            if (match == presets_.end() && !presets_.empty()) {
                track.bank = presets_.front().bank;
                track.preset = presets_.front().preset;
            }
        }
        audio_->setGain(static_cast<float>(song_.volume));
        audio_->applyEffects(song_.effects);
        applyTrackPrograms();
        settings_.setValue(QStringLiteral("lastSoundFontPath"), song_.soundFontPath);
        settings_.setValue(QStringLiteral("lastSessionMode"), QStringLiteral("soundfont"));
        updateSoundFontInfo();
        refreshTrackList();
        markModified();
        if (showMessages)
            statusBar()->showMessage(QStringLiteral("✅ SoundFont cargado: %1 · %2 presets")
                                         .arg(QFileInfo(path).fileName()).arg(presets_.size()), 5000);
        return true;
    }

    void updateSoundFontInfo()
    {
        if (song_.soundFontPath.isEmpty()) {
            soundFontStatus_->setText(QStringLiteral("🎹 Sin SoundFont"));
            soundFontName_->setText(QStringLiteral("Todavía no has cargado ningún SF2."));
            presetCountLabel_->setText(QStringLiteral("0 instrumentos"));
            return;
        }
        const QFileInfo info(song_.soundFontPath);
        soundFontStatus_->setText(QStringLiteral("🎹 %1 · %2 presets").arg(info.fileName()).arg(presets_.size()));
        soundFontName_->setText(info.fileName() + QStringLiteral("\n") + song_.soundFontPath);
        presetCountLabel_->setText(QStringLiteral("%1 instrumentos · %2 MB")
                                       .arg(presets_.size()).arg(static_cast<double>(info.size()) / 1048576.0, 0, 'f', 1));
    }

    double songLengthBeats() const
    {
        double end = 16.0;
        for (const Track &track : song_.tracks) {
            for (const Note &note : track.notes)
                end = std::max(end, note.start + note.length);
        }
        return std::ceil(end / 4.0) * 4.0;
    }

    double currentTransportBeat() const
    {
        if (playing_)
            return playbackStartBeat_ + static_cast<double>(playClock_.elapsed()) * song_.bpm / 60000.0;
        return playbackPositionBeats_;
    }

    QString formatTime(double seconds) const
    {
        const int tenths = std::max(0, static_cast<int>(std::llround(seconds * 10.0)));
        const int minutes = tenths / 600;
        const int remainingSeconds = (tenths / 10) % 60;
        const int decimal = tenths % 10;
        return QStringLiteral("%1:%2.%3").arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(remainingSeconds, 2, 10, QLatin1Char('0')).arg(decimal);
    }

    void updateTransportUi()
    {
        if (!positionSlider_ || !positionTimeLabel_ || !durationTimeLabel_)
            return;
        const double endBeat = std::max(1.0, songLengthBeats());
        const double beat = std::clamp(currentTransportBeat(), 0.0, endBeat);
        const double durationSeconds = endBeat * 60.0 / song_.bpm;
        const double positionSeconds = beat * 60.0 / song_.bpm;
        // Do not move the thumb under the user's pointer while the timeline is being dragged.
        // The 20 ms playback timer continues updating the time labels, and the user's drag
        // remains the authoritative seek position until they release the slider.
        updatingTransportUi_ = true;
        if (!positionSlider_->isSliderDown())
            positionSlider_->setValue(static_cast<int>(std::lround(beat / endBeat * 10000.0)));
        updatingTransportUi_ = false;
        positionTimeLabel_->setText(formatTime(positionSeconds));
        durationTimeLabel_->setText(formatTime(durationSeconds));
        if (playPauseButton_) {
            if (playing_)
                playPauseButton_->setText(QStringLiteral("⏸ Pausar"));
            else if (paused_ || beat > 0.0001)
                playPauseButton_->setText(QStringLiteral("▶ Reanudar"));
            else
                playPauseButton_->setText(QStringLiteral("▶ Reproducir"));
        }
    }

    void triggerNotesAtBeat(double beat)
    {
        for (std::size_t trackIndex = 0; trackIndex < song_.tracks.size(); ++trackIndex) {
            if (!trackIsAudible(song_, trackIndex))
                continue;
            const int channel = channelForTrack(trackIndex);
            for (const Note &note : song_.tracks[trackIndex].notes) {
                if (note.start <= beat + 0.000001 && note.start + note.length > beat + 0.000001)
                    audio_->noteOn(channel, note.pitch, note.velocity);
            }
        }
    }

    void seekToBeat(double beat)
    {
        const double end = songLengthBeats();
        playbackPositionBeats_ = std::clamp(beat, 0.0, end);
        if (playing_) {
            audio_->allSoundsOff();
            playbackStartBeat_ = playbackPositionBeats_;
            playClock_.restart();
            lastBeat_ = playbackPositionBeats_;
            triggerNotesAtBeat(playbackPositionBeats_);
        }
        if (roll_)
            roll_->setPlayhead(playbackPositionBeats_);
        updateTransportUi();
    }

    void jumpBars(int bars)
    {
        seekToBeat(currentTransportBeat() + static_cast<double>(bars * 4));
    }

    void togglePlayback()
    {
        if (playing_) {
            playbackPositionBeats_ = std::clamp(currentTransportBeat(), 0.0, songLengthBeats());
            playTimer_.stop();
            playing_ = false;
            paused_ = true;
            audio_->allSoundsOff();
            roll_->setPlayhead(playbackPositionBeats_);
            updateTransportUi();
            statusBar()->showMessage(QStringLiteral("⏸ Reproducción pausada. Puedes mover la posición y reanudar."), 2500);
        } else {
            startPlayback();
        }
    }

    void startPlayback()
    {
        if (audio_->soundFontId() < 0) {
            QMessageBox::information(this, QStringLiteral("Primero carga un SoundFont"),
                                     QStringLiteral("Pulsa «📂 Abrir SF2» y elige tu archivo SoundFont para escuchar los instrumentos."));
            return;
        }
        if (!audio_->audioOutputAvailable()) {
            QMessageBox::warning(this, QStringLiteral("No hay salida de audio"),
                                 audio_->audioOutputError().isEmpty()
                                     ? QStringLiteral("Qt Multimedia no ha podido iniciar la salida de audio predeterminada de KDE.")
                                     : audio_->audioOutputError());
            return;
        }
        if (playing_)
            return;
        if (playbackPositionBeats_ >= songLengthBeats() - 0.0001)
            playbackPositionBeats_ = 0.0;
        audio_->setGain(static_cast<float>(song_.volume));
        audio_->applyEffects(song_.effects);
        applyTrackPrograms();
        audio_->allSoundsOff();
        playbackStartBeat_ = playbackPositionBeats_;
        lastBeat_ = playbackPositionBeats_;
        triggerNotesAtBeat(playbackPositionBeats_);
        playing_ = true;
        paused_ = false;
        playClock_.restart();
        playTimer_.start();
        updateTransportUi();
        statusBar()->showMessage(QStringLiteral("▶ Reproduciendo… · Espacio para pausar"));
    }

    void stopPlayback(bool showStatus = true)
    {
        playTimer_.stop();
        playing_ = false;
        paused_ = false;
        playbackPositionBeats_ = 0.0;
        playbackStartBeat_ = 0.0;
        lastBeat_ = -0.001;
        audio_->allSoundsOff();
        if (roll_)
            roll_->setPlayhead(-1.0);
        updateTransportUi();
        if (showStatus)
            statusBar()->showMessage(QStringLiteral("⏹ Reproducción detenida y vuelta al inicio."), 1800);
    }

    void playbackTick()
    {
        if (!playing_)
            return;
        double beat = currentTransportBeat();
        const double end = songLengthBeats();
        if (beat >= end) {
            if (song_.loop) {
                audio_->allSoundsOff();
                playbackStartBeat_ = 0.0;
                playbackPositionBeats_ = 0.0;
                playClock_.restart();
                lastBeat_ = 0.0;
                beat = 0.0;
                triggerNotesAtBeat(0.0);
            } else {
                playbackPositionBeats_ = end;
                playTimer_.stop();
                playing_ = false;
                paused_ = false;
                audio_->allSoundsOff();
                roll_->setPlayhead(end);
                updateTransportUi();
                statusBar()->showMessage(QStringLiteral("🏁 La canción ha terminado."), 2500);
                return;
            }
        }
        for (std::size_t trackIndex = 0; trackIndex < song_.tracks.size(); ++trackIndex) {
            if (!trackIsAudible(song_, trackIndex))
                continue;
            const int channel = channelForTrack(trackIndex);
            for (const Note &note : song_.tracks[trackIndex].notes) {
                const double noteEnd = note.start + note.length;
                if (note.start > lastBeat_ && note.start <= beat + 0.000001)
                    audio_->noteOn(channel, note.pitch, note.velocity);
                if (noteEnd > lastBeat_ && noteEnd <= beat + 0.000001)
                    audio_->noteOff(channel, note.pitch);
            }
        }
        lastBeat_ = beat;
        playbackPositionBeats_ = beat;
        roll_->setPlayhead(beat);
        updateTransportUi();
    }

    QJsonObject projectJson() const
    {
        QJsonObject root;
        root[QStringLiteral("magic")] = QStringLiteral("LCMS");
        root[QStringLiteral("format")] = QStringLiteral("LyndsCorpMusicStudioProject");
        root[QStringLiteral("version")] = 2;
        root[QStringLiteral("bpm")] = song_.bpm;
        root[QStringLiteral("volume")] = song_.volume;
        root[QStringLiteral("loop")] = song_.loop;
        root[QStringLiteral("soundfontAbsolute")] = song_.soundFontPath;
        if (!song_.soundFontPath.isEmpty() && !projectPath_.isEmpty()) {
            const QDir projectDir(QFileInfo(projectPath_).absolutePath());
            root[QStringLiteral("soundfontRelative")] = projectDir.relativeFilePath(song_.soundFontPath);
        } else {
            root[QStringLiteral("soundfontRelative")] = QString();
        }
        QJsonObject effects;
        effects[QStringLiteral("reverbEnabled")] = song_.effects.reverbEnabled;
        effects[QStringLiteral("reverbRoom")] = song_.effects.reverbRoom;
        effects[QStringLiteral("reverbDamping")] = song_.effects.reverbDamping;
        effects[QStringLiteral("reverbWidth")] = song_.effects.reverbWidth;
        effects[QStringLiteral("reverbLevel")] = song_.effects.reverbLevel;
        effects[QStringLiteral("chorusEnabled")] = song_.effects.chorusEnabled;
        effects[QStringLiteral("chorusVoices")] = song_.effects.chorusVoices;
        effects[QStringLiteral("chorusLevel")] = song_.effects.chorusLevel;
        effects[QStringLiteral("chorusSpeed")] = song_.effects.chorusSpeed;
        effects[QStringLiteral("chorusDepth")] = song_.effects.chorusDepth;
        root[QStringLiteral("effects")] = effects;

        QJsonArray tracks;
        for (const Track &track : song_.tracks) {
            QJsonObject trackObject;
            trackObject[QStringLiteral("name")] = track.name;
            trackObject[QStringLiteral("bank")] = track.bank;
            trackObject[QStringLiteral("preset")] = track.preset;
            trackObject[QStringLiteral("color")] = track.color.name();
            trackObject[QStringLiteral("volume")] = track.volume;
            trackObject[QStringLiteral("pan")] = track.pan;
            trackObject[QStringLiteral("reverbSend")] = track.reverbSend;
            trackObject[QStringLiteral("chorusSend")] = track.chorusSend;
            trackObject[QStringLiteral("muted")] = track.muted;
            trackObject[QStringLiteral("solo")] = track.solo;
            QJsonArray notes;
            for (const Note &note : track.notes) {
                QJsonObject noteObject;
                noteObject[QStringLiteral("pitch")] = note.pitch;
                noteObject[QStringLiteral("start")] = note.start;
                noteObject[QStringLiteral("length")] = note.length;
                noteObject[QStringLiteral("velocity")] = note.velocity;
                notes.append(noteObject);
            }
            trackObject[QStringLiteral("notes")] = notes;
            tracks.append(trackObject);
        }
        root[QStringLiteral("tracks")] = tracks;
        return root;
    }

    bool saveProject(bool forceSaveAs)
    {
        if (projectPath_.isEmpty() || forceSaveAs || needsMigration_) {
            QString suggested = QStringLiteral("Mi canción.lcms");
            if (needsMigration_ && !projectPath_.isEmpty()) {
                const QFileInfo legacyInfo(projectPath_);
                suggested = legacyInfo.absolutePath() + QDir::separator() + legacyInfo.completeBaseName() + QStringLiteral(".lcms");
            } else if (!projectPath_.isEmpty()) {
                suggested = projectPath_;
            }
            const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Guardar proyecto LCMS"), suggested,
                                                              QStringLiteral("Lynds Corp Music Studio (*.lcms)"));
            if (path.isEmpty())
                return false;
            projectPath_ = path.endsWith(QStringLiteral(".lcms"), Qt::CaseInsensitive) ? path : path + QStringLiteral(".lcms");
        }
        QSaveFile file(projectPath_);
        if (!file.open(QIODevice::WriteOnly)) {
            QMessageBox::critical(this, QStringLiteral("Error al guardar"), file.errorString());
            return false;
        }
        const QByteArray bytes = QJsonDocument(projectJson()).toJson(QJsonDocument::Indented);
        if (file.write(bytes) != bytes.size() || !file.commit()) {
            QMessageBox::critical(this, QStringLiteral("Error al guardar"), file.errorString());
            return false;
        }
        modified_ = false;
        needsMigration_ = false;
        settings_.setValue(QStringLiteral("lastProjectPath"), projectPath_);
        settings_.setValue(QStringLiteral("lastSoundFontPath"), song_.soundFontPath);
        settings_.setValue(QStringLiteral("lastSessionMode"), QStringLiteral("project"));
        updateWindowTitle();
        statusBar()->showMessage(QStringLiteral("💾 Proyecto LCMS guardado: %1").arg(QFileInfo(projectPath_).fileName()), 3500);
        return true;
    }

    bool confirmDiscardChanges()
    {
        if (!modified_)
            return true;
        const QMessageBox::StandardButton result = QMessageBox::question(
            this, QStringLiteral("Cambios sin guardar"),
            QStringLiteral("Hay cambios sin guardar. ¿Quieres guardarlos antes de continuar?"),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
        if (result == QMessageBox::Cancel)
            return false;
        if (result == QMessageBox::Save)
            return saveProject(false);
        return true;
    }

    void newProject()
    {
        if (!confirmDiscardChanges())
            return;
        stopPlayback(false);
        Song fresh;
        fresh.soundFontPath = song_.soundFontPath;
        fresh.volume = song_.volume;
        fresh.effects = song_.effects;
        Track track;
        track.name = QStringLiteral("Pista 1");
        track.color = trackColor(0);
        if (!presets_.empty()) {
            track.bank = presets_.front().bank;
            track.preset = presets_.front().preset;
        }
        fresh.tracks.push_back(track);
        song_ = std::move(fresh);
        clearUndoHistory();
        projectPath_.clear();
        modified_ = false;
        needsMigration_ = false;
        settings_.setValue(QStringLiteral("lastSessionMode"), song_.soundFontPath.isEmpty()
                               ? QStringLiteral("empty") : QStringLiteral("soundfont"));
        settings_.setValue(QStringLiteral("lastSoundFontPath"), song_.soundFontPath);
        updateSongControls();
        refreshTrackList();
        applyTrackPrograms();
        roll_->refresh();
        updateWindowTitle();
        statusBar()->showMessage(QStringLiteral("✨ Proyecto nuevo listo."), 2500);
    }

    void openProject()
    {
        if (!confirmDiscardChanges())
            return;
        const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Abrir proyecto"),
                                                          settings_.value(QStringLiteral("lastProjectPath")).toString(),
                                                          QStringLiteral("Proyectos LCMS (*.lcms);;Proyectos Sonora antiguos (*.sonora);;Todos los archivos (*)"));
        if (!path.isEmpty())
            loadProjectFromPath(path, true);
    }

    bool loadProjectFromPath(const QString &path, bool promptForMissingSoundFont)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            QMessageBox::critical(this, QStringLiteral("No se pudo abrir"), file.errorString());
            return false;
        }
        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            QMessageBox::critical(this, QStringLiteral("Proyecto no válido"), parseError.errorString());
            return false;
        }
        const QJsonObject root = document.object();
        const QString format = root.value(QStringLiteral("format")).toString();
        const bool legacy = format == QStringLiteral("SonoraStudioProject");
        if (!legacy && (format != QStringLiteral("LyndsCorpMusicStudioProject") ||
                        root.value(QStringLiteral("magic")).toString() != QStringLiteral("LCMS"))) {
            QMessageBox::critical(this, QStringLiteral("Formato no reconocido"),
                                  QStringLiteral("Este archivo no parece un proyecto de Lynds Corp Music Studio."));
            return false;
        }

        const QDir projectDir(QFileInfo(path).absolutePath());
        QString sf2Path;
        const QString relativePath = root.value(QStringLiteral("soundfontRelative")).toString();
        const QString oldPath = root.value(QStringLiteral("soundfont")).toString();
        const QString absolutePath = root.value(QStringLiteral("soundfontAbsolute")).toString();
        if (!relativePath.isEmpty()) {
            const QString candidate = projectDir.absoluteFilePath(relativePath);
            if (QFileInfo::exists(candidate))
                sf2Path = QFileInfo(candidate).canonicalFilePath();
        }
        if (sf2Path.isEmpty()) {
            const QString candidate = !absolutePath.isEmpty() ? absolutePath : oldPath;
            if (!candidate.isEmpty() && QFileInfo::exists(candidate))
                sf2Path = QFileInfo(candidate).canonicalFilePath();
        }
        const bool projectHadSoundFont = !relativePath.isEmpty() || !absolutePath.isEmpty() || !oldPath.isEmpty();

        // Projects created without an embedded SF2 reference should reuse the
        // SoundFont from the user's last session instead of unloading it.
        // Once the project is saved, its absolute/relative SF2 paths become
        // part of the .lcms file as usual.
        if (sf2Path.isEmpty() && !projectHadSoundFont) {
            const QString rememberedSoundFont = settings_.value(QStringLiteral("lastSoundFontPath")).toString();
            if (!rememberedSoundFont.isEmpty() && QFileInfo::exists(rememberedSoundFont))
                sf2Path = QFileInfo(rememberedSoundFont).canonicalFilePath();
            if (sf2Path.isEmpty() && !rememberedSoundFont.isEmpty() && QFileInfo::exists(rememberedSoundFont))
                sf2Path = QFileInfo(rememberedSoundFont).absoluteFilePath();
        }
        if (projectHadSoundFont && sf2Path.isEmpty() && promptForMissingSoundFont) {
            sf2Path = QFileDialog::getOpenFileName(this, QStringLiteral("Localizar el SoundFont del proyecto"),
                                                   settings_.value(QStringLiteral("lastSoundFontPath")).toString(),
                                                   QStringLiteral("SoundFonts (*.sf2 *.sf3)"));
            if (sf2Path.isEmpty())
                return false;
        }

        stopPlayback(false);
        std::vector<PresetInfo> loadedPresets;
        if (!sf2Path.isEmpty()) {
            QString error;
            if (!audio_->loadSoundFont(sf2Path, &error)) {
                QMessageBox::critical(this, QStringLiteral("No se pudo cargar el SoundFont"), error);
                return false;
            }
            loadedPresets = audio_->presets();
            audioSoundFontPath_ = sf2Path;
        } else {
            audio_->unloadSoundFont();
            audioSoundFontPath_.clear();
        }

        Song loaded;
        loaded.bpm = std::clamp(root.value(QStringLiteral("bpm")).toDouble(110.0), 30.0, 300.0);
        loaded.volume = std::clamp(root.value(QStringLiteral("volume")).toDouble(0.72), 0.0, 1.0);
        loaded.loop = root.value(QStringLiteral("loop")).toBool(true);
        loaded.soundFontPath = sf2Path;
        const QJsonObject fx = root.value(QStringLiteral("effects")).toObject();
        loaded.effects.reverbEnabled = fx.value(QStringLiteral("reverbEnabled")).toBool(true);
        loaded.effects.reverbRoom = std::clamp(fx.value(QStringLiteral("reverbRoom")).toDouble(0.65), 0.0, 1.0);
        loaded.effects.reverbDamping = std::clamp(fx.value(QStringLiteral("reverbDamping")).toDouble(0.35), 0.0, 1.0);
        loaded.effects.reverbWidth = std::clamp(fx.value(QStringLiteral("reverbWidth")).toDouble(100.0), 0.0, 100.0);
        loaded.effects.reverbLevel = std::clamp(fx.value(QStringLiteral("reverbLevel")).toDouble(0.42), 0.0, 1.0);
        loaded.effects.chorusEnabled = fx.value(QStringLiteral("chorusEnabled")).toBool(true);
        loaded.effects.chorusVoices = std::clamp(fx.value(QStringLiteral("chorusVoices")).toInt(3), 0, 8);
        loaded.effects.chorusLevel = std::clamp(fx.value(QStringLiteral("chorusLevel")).toDouble(0.35), 0.0, 10.0);
        loaded.effects.chorusSpeed = std::clamp(fx.value(QStringLiteral("chorusSpeed")).toDouble(0.25), 0.1, 5.0);
        loaded.effects.chorusDepth = std::clamp(fx.value(QStringLiteral("chorusDepth")).toDouble(7.0), 0.0, 21.0);

        const QJsonArray tracks = root.value(QStringLiteral("tracks")).toArray();
        for (const QJsonValue &trackValue : tracks) {
            if (!trackValue.isObject() || loaded.tracks.size() >= static_cast<std::size_t>(kMaximumTracks))
                continue;
            const QJsonObject object = trackValue.toObject();
            Track track;
            track.name = object.value(QStringLiteral("name")).toString(QStringLiteral("Pista"));
            track.bank = std::max(0, object.value(QStringLiteral("bank")).toInt());
            track.preset = std::max(0, object.value(QStringLiteral("preset")).toInt());
            const QColor parsedColor(object.value(QStringLiteral("color")).toString());
            if (parsedColor.isValid())
                track.color = parsedColor;
            track.volume = std::clamp(object.value(QStringLiteral("volume")).toInt(100), 0, 127);
            track.pan = std::clamp(object.value(QStringLiteral("pan")).toInt(64), 0, 127);
            track.reverbSend = std::clamp(object.value(QStringLiteral("reverbSend")).toInt(75), 0, 127);
            track.chorusSend = std::clamp(object.value(QStringLiteral("chorusSend")).toInt(35), 0, 127);
            track.muted = object.value(QStringLiteral("muted")).toBool(false);
            track.solo = object.value(QStringLiteral("solo")).toBool(false);
            for (const QJsonValue &noteValue : object.value(QStringLiteral("notes")).toArray()) {
                if (!noteValue.isObject())
                    continue;
                const QJsonObject noteObject = noteValue.toObject();
                Note note;
                note.pitch = std::clamp(noteObject.value(QStringLiteral("pitch")).toInt(60), kLowestPitch, kHighestPitch);
                note.start = std::clamp(noteObject.value(QStringLiteral("start")).toDouble(), 0.0, 4096.0);
                note.length = std::clamp(noteObject.value(QStringLiteral("length")).toDouble(1.0), 0.0625, 256.0);
                note.velocity = std::clamp(noteObject.value(QStringLiteral("velocity")).toInt(100), 1, 127);
                track.notes.push_back(note);
            }
            if (!loadedPresets.empty()) {
                const auto match = std::find_if(loadedPresets.begin(), loadedPresets.end(), [&track](const PresetInfo &preset) {
                    return preset.bank == track.bank && preset.preset == track.preset;
                });
                if (match == loadedPresets.end()) {
                    track.bank = loadedPresets.front().bank;
                    track.preset = loadedPresets.front().preset;
                }
            }
            loaded.tracks.push_back(track);
        }
        if (loaded.tracks.empty()) {
            Track track;
            track.name = QStringLiteral("Pista 1");
            if (!loadedPresets.empty()) {
                track.bank = loadedPresets.front().bank;
                track.preset = loadedPresets.front().preset;
            }
            loaded.tracks.push_back(track);
        }

        song_ = std::move(loaded);
        clearUndoHistory();
        presets_ = std::move(loadedPresets);
        projectPath_ = QFileInfo(path).absoluteFilePath();
        needsMigration_ = legacy;
        modified_ = false;
        updateSongControls();
        updateSoundFontInfo();
        refreshTrackList();
        applyTrackPrograms();
        roll_->refresh();
        settings_.setValue(QStringLiteral("lastProjectPath"), projectPath_);
        settings_.setValue(QStringLiteral("lastSoundFontPath"), song_.soundFontPath);
        settings_.setValue(QStringLiteral("lastSessionMode"), QStringLiteral("project"));
        updateWindowTitle();
        statusBar()->showMessage(QStringLiteral("📁 Proyecto abierto: %1").arg(QFileInfo(path).fileName()), 4000);
        return true;
    }

    void updateSongControls()
    {
        tempoSpin_->blockSignals(true);
        tempoSpin_->setValue(static_cast<int>(std::lround(song_.bpm)));
        tempoSpin_->blockSignals(false);
        loopCheck_->blockSignals(true);
        loopCheck_->setChecked(song_.loop);
        loopCheck_->blockSignals(false);
        masterVolumeSlider_->blockSignals(true);
        masterVolumeSlider_->setValue(static_cast<int>(std::lround(song_.volume * 100.0)));
        masterVolumeSlider_->blockSignals(false);
        masterVolumeValue_->setText(QStringLiteral("%1%").arg(static_cast<int>(std::lround(song_.volume * 100.0))));
        audio_->setGain(static_cast<float>(song_.volume));
        audio_->applyEffects(song_.effects);
        updateTransportUi();
    }

    void restoreWindowState()
    {
        const QByteArray geometry = settings_.value(QStringLiteral("windowGeometry")).toByteArray();
        if (!geometry.isEmpty())
            restoreGeometry(geometry);
        const QByteArray state = settings_.value(QStringLiteral("windowState")).toByteArray();
        if (!state.isEmpty())
            restoreState(state);
    }

    void restoreLastSession()
    {
        const QString mode = settings_.value(QStringLiteral("lastSessionMode"), QStringLiteral("project")).toString();
        const QString lastProject = settings_.value(QStringLiteral("lastProjectPath")).toString();
        const QString lastSoundFont = settings_.value(QStringLiteral("lastSoundFontPath")).toString();

        if (mode == QStringLiteral("soundfont")) {
            if (!lastSoundFont.isEmpty() && QFileInfo::exists(lastSoundFont)) {
                loadSoundFont(lastSoundFont, false);
                modified_ = false;
                updateWindowTitle();
                return;
            }
        } else if (mode == QStringLiteral("project")) {
            if (!lastProject.isEmpty() && QFileInfo::exists(lastProject)) {
                if (loadProjectFromPath(lastProject, true))
                    return;
            }
        } else if (mode == QStringLiteral("empty")) {
            return;
        }

        if (!lastSoundFont.isEmpty() && QFileInfo::exists(lastSoundFont)) {
            loadSoundFont(lastSoundFont, false);
            modified_ = false;
            updateWindowTitle();
        }
    }

    void persistSession()
    {
        settings_.setValue(QStringLiteral("lastSoundFontPath"), song_.soundFontPath);
        if (!projectPath_.isEmpty())
            settings_.setValue(QStringLiteral("lastProjectPath"), projectPath_);
        settings_.sync();
    }

    void exportWav()
    {
        exportDialog();
    }

    void exportDialog()
    {
        QString selectedFilter = QStringLiteral("WAV PCM 16 bits (*.wav)");
        const QString filters = QStringList{
            QStringLiteral("WAV PCM 16 bits (*.wav)"),
            QStringLiteral("WAV PCM 24 bits (*.wav)"),
            QStringLiteral("WAV Float 32 bits (*.wav)"),
            QStringLiteral("AIFF PCM 16 bits (*.aiff *.aif)"),
            QStringLiteral("FLAC sin pérdida (*.flac) · requiere FFmpeg"),
            QStringLiteral("OGG Vorbis (*.ogg) · requiere FFmpeg"),
            QStringLiteral("MP3 (*.mp3) · requiere FFmpeg"),
            QStringLiteral("MIDI estándar (*.mid *.midi)"),
            QStringLiteral("Lista de notas CSV (*.csv)")
        }.join(QStringLiteral(";;"));
        const QString suggested = QFileInfo(projectPath_.isEmpty() ? QStringLiteral("Mi canción.lcms") : projectPath_)
                                      .dir().filePath(QFileInfo(projectPath_.isEmpty() ? QStringLiteral("Mi canción") : projectPath_)
                                      .completeBaseName() + QStringLiteral(".wav"));
        const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("📤 Exportar proyecto"),
                                                          suggested, filters, &selectedFilter);
        if (path.isEmpty())
            return;

        if (selectedFilter.startsWith(QStringLiteral("MIDI"))) {
            QString outputPath = path;
            const QString suffix = QFileInfo(outputPath).suffix().toLower();
            if (suffix != QStringLiteral("mid") && suffix != QStringLiteral("midi")) {
                if (!suffix.isEmpty())
                    outputPath = QFileInfo(outputPath).dir().filePath(QFileInfo(outputPath).completeBaseName());
                outputPath += QStringLiteral(".mid");
            }
            exportMidiTo(outputPath);
            return;
        }
        if (selectedFilter.startsWith(QStringLiteral("Lista de notas"))) {
            QString outputPath = path;
            if (QFileInfo(outputPath).suffix().compare(QStringLiteral("csv"), Qt::CaseInsensitive) != 0) {
                if (!QFileInfo(outputPath).suffix().isEmpty())
                    outputPath = QFileInfo(outputPath).dir().filePath(QFileInfo(outputPath).completeBaseName());
                outputPath += QStringLiteral(".csv");
            }
            exportNotesCsv(outputPath);
            return;
        }

        if (song_.soundFontPath.isEmpty() || !QFileInfo::exists(song_.soundFontPath)) {
            QMessageBox::information(this, QStringLiteral("Falta el SoundFont"),
                                     QStringLiteral("Carga primero un archivo .sf2 para exportar audio. MIDI y CSV no necesitan SoundFont."));
            return;
        }

        const bool exportFlac = selectedFilter.startsWith(QStringLiteral("FLAC"));
        const bool exportOgg = selectedFilter.startsWith(QStringLiteral("OGG"));
        const bool exportMp3 = selectedFilter.startsWith(QStringLiteral("MP3"));
        if (exportFlac || exportOgg || exportMp3) {
            exportCompressedAudio(path, exportFlac ? QStringLiteral("flac") :
                                         (exportOgg ? QStringLiteral("ogg") : QStringLiteral("mp3")));
            return;
        }

        AudioExportFormat format = AudioExportFormat::WavPcm16;
        QString suffix = QStringLiteral("wav");
        if (selectedFilter.startsWith(QStringLiteral("WAV PCM 24")))
            format = AudioExportFormat::WavPcm24;
        else if (selectedFilter.startsWith(QStringLiteral("WAV Float")))
            format = AudioExportFormat::WavFloat32;
        else if (selectedFilter.startsWith(QStringLiteral("AIFF"))) {
            format = AudioExportFormat::AiffPcm16;
            suffix = QStringLiteral("aiff");
        }
        QString outputPath = path;
        const QString currentSuffix = QFileInfo(outputPath).suffix().toLower();
        const bool correctSuffix = suffix == QStringLiteral("wav")
                                       ? currentSuffix == QStringLiteral("wav")
                                       : (currentSuffix == QStringLiteral("aiff") || currentSuffix == QStringLiteral("aif"));
        if (!correctSuffix) {
            if (!currentSuffix.isEmpty())
                outputPath = QFileInfo(outputPath).dir().filePath(QFileInfo(outputPath).completeBaseName());
            outputPath += QLatin1Char('.') + suffix;
        }

        QApplication::setOverrideCursor(Qt::WaitCursor);
        const bool ok = renderAudio(outputPath, format);
        QApplication::restoreOverrideCursor();
        if (!ok) {
            QMessageBox::critical(this, QStringLiteral("No se pudo exportar"),
                                  QStringLiteral("FluidSynth no pudo renderizar el proyecto. Comprueba el SoundFont y el espacio disponible."));
            return;
        }
        statusBar()->showMessage(QStringLiteral("✅ Exportación completada: %1").arg(QFileInfo(outputPath).fileName()), 5000);
        QMessageBox::information(this, QStringLiteral("Exportación terminada"),
                                 QStringLiteral("El archivo se ha exportado correctamente:\n%1").arg(outputPath));
    }

    void exportCompressedAudio(const QString &path, const QString &codec)
    {
        const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
        if (ffmpeg.isEmpty()) {
            QMessageBox::information(this, QStringLiteral("Falta FFmpeg"),
                                     QStringLiteral("Para exportar FLAC, OGG o MP3 instala FFmpeg:\n\nsudo apt install ffmpeg"));
            return;
        }
        QString outputPath = path;
        const QString suffix = QFileInfo(outputPath).suffix().toLower();
        if (suffix != codec) {
            if (!suffix.isEmpty())
                outputPath = QFileInfo(outputPath).dir().filePath(QFileInfo(outputPath).completeBaseName());
            outputPath += QLatin1Char('.') + codec;
        }
        QTemporaryDir temporaryDirectory;
        if (!temporaryDirectory.isValid()) {
            QMessageBox::critical(this, QStringLiteral("No se pudo crear el archivo temporal"),
                                  QStringLiteral("El sistema no ha podido crear una carpeta temporal para la exportación."));
            return;
        }
        const QString temporaryWav = temporaryDirectory.filePath(QStringLiteral("render.wav"));
        QApplication::setOverrideCursor(Qt::WaitCursor);
        if (!renderAudio(temporaryWav, AudioExportFormat::WavPcm16)) {
            QApplication::restoreOverrideCursor();
            QMessageBox::critical(this, QStringLiteral("No se pudo renderizar"),
                                  QStringLiteral("FluidSynth no pudo generar el audio temporal. Comprueba el SoundFont."));
            return;
        }

        const QString temporaryEncoded = temporaryDirectory.filePath(QStringLiteral("encoded.%1").arg(codec));
        QStringList arguments = {QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"),
                                 QStringLiteral("error"), QStringLiteral("-y"),
                                 QStringLiteral("-i"), temporaryWav, QStringLiteral("-vn")};
        if (codec == QStringLiteral("flac")) {
            arguments << QStringLiteral("-c:a") << QStringLiteral("flac")
                      << QStringLiteral("-compression_level") << QStringLiteral("8");
        } else if (codec == QStringLiteral("ogg")) {
            arguments << QStringLiteral("-c:a") << QStringLiteral("libvorbis")
                      << QStringLiteral("-q:a") << QStringLiteral("6");
        } else {
            arguments << QStringLiteral("-c:a") << QStringLiteral("libmp3lame")
                      << QStringLiteral("-q:a") << QStringLiteral("2");
        }
        arguments << temporaryEncoded;
        QProcess process;
        process.start(ffmpeg, arguments);
        const bool started = process.waitForStarted();
        const bool finished = started && process.waitForFinished(-1);
        const QString errorText = QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
        const bool success = finished && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
        QApplication::restoreOverrideCursor();
        if (!success) {
            const QString detail = !errorText.isEmpty() ? errorText : process.errorString();
            QMessageBox::critical(this, QStringLiteral("No se pudo codificar el audio"),
                                  QStringLiteral("FFmpeg no pudo crear el archivo %1.\n\n%2").arg(codec, detail));
            return;
        }
        QFile encodedFile(temporaryEncoded);
        QSaveFile destination(outputPath);
        if (!encodedFile.open(QIODevice::ReadOnly) || !destination.open(QIODevice::WriteOnly)) {
            QMessageBox::critical(this, QStringLiteral("No se pudo guardar el audio"),
                                  encodedFile.isOpen() ? destination.errorString() : encodedFile.errorString());
            return;
        }
        bool copyOk = true;
        while (!encodedFile.atEnd()) {
            const QByteArray chunk = encodedFile.read(1024 * 1024);
            if (chunk.isEmpty() && encodedFile.error() != QFileDevice::NoError) {
                copyOk = false;
                break;
            }
            if (destination.write(chunk) != chunk.size()) {
                copyOk = false;
                break;
            }
        }
        encodedFile.close();
        if (!copyOk || !destination.commit()) {
            destination.cancelWriting();
            QMessageBox::critical(this, QStringLiteral("No se pudo guardar el audio"), destination.errorString());
            return;
        }
        statusBar()->showMessage(QStringLiteral("✅ Audio %1 exportado: %2").arg(codec.toUpper(), QFileInfo(outputPath).fileName()), 5000);
        QMessageBox::information(this, QStringLiteral("Exportación terminada"),
                                 QStringLiteral("El archivo %1 se ha creado correctamente.").arg(outputPath));
    }

    bool renderAudio(const QString &path, AudioExportFormat format) const
    {
        fluid_settings_t *settings = new_fluid_settings();
        if (!settings)
            return false;
        fluid_settings_setnum(settings, "synth.sample-rate", static_cast<double>(kSampleRate));
        fluid_settings_setnum(settings, "synth.gain", song_.volume);
        fluid_settings_setint(settings, "synth.polyphony", 512);
        fluid_settings_setint(settings, "synth.reverb.active", song_.effects.reverbEnabled ? 1 : 0);
        fluid_settings_setint(settings, "synth.chorus.active", song_.effects.chorusEnabled ? 1 : 0);
        fluid_synth_t *synth = new_fluid_synth(settings);
        if (!synth) {
            delete_fluid_settings(settings);
            return false;
        }
        const QByteArray sf2 = QFile::encodeName(song_.soundFontPath);
        const int sfid = fluid_synth_sfload(synth, sf2.constData(), 1);
        if (sfid == FLUID_FAILED) {
            delete_fluid_synth(synth);
            delete_fluid_settings(settings);
            return false;
        }
        fluid_synth_set_reverb(synth, song_.effects.reverbRoom, song_.effects.reverbDamping,
                               song_.effects.reverbWidth, song_.effects.reverbEnabled ? song_.effects.reverbLevel : 0.0);
        fluid_synth_set_chorus(synth, song_.effects.chorusVoices,
                               song_.effects.chorusEnabled ? song_.effects.chorusLevel : 0.0,
                               song_.effects.chorusSpeed, song_.effects.chorusDepth, FLUID_CHORUS_MOD_SINE);

        struct RenderEvent { std::int64_t frame; bool noteOn; int channel; int pitch; int velocity; };
        std::vector<RenderEvent> events;
        double endBeat = 16.0;
        for (std::size_t i = 0; i < song_.tracks.size(); ++i) {
            const Track &track = song_.tracks[i];
            if (!trackIsAudible(song_, i))
                continue;
            const int channel = channelForTrack(i);
            fluid_synth_program_select(synth, channel, sfid, track.bank, track.preset);
            fluid_synth_cc(synth, channel, 7, track.volume);
            fluid_synth_cc(synth, channel, 10, track.pan);
            fluid_synth_cc(synth, channel, 91, track.reverbSend);
            fluid_synth_cc(synth, channel, 93, track.chorusSend);
            for (const Note &note : track.notes) {
                const auto onFrame = static_cast<std::int64_t>(std::llround(note.start * 60.0 / song_.bpm * kSampleRate));
                const auto offFrame = static_cast<std::int64_t>(std::llround((note.start + note.length) * 60.0 / song_.bpm * kSampleRate));
                events.push_back({onFrame, true, channel, note.pitch, note.velocity});
                events.push_back({offFrame, false, channel, note.pitch, 0});
                endBeat = std::max(endBeat, note.start + note.length);
            }
        }
        std::sort(events.begin(), events.end(), [](const RenderEvent &a, const RenderEvent &b) {
            if (a.frame != b.frame)
                return a.frame < b.frame;
            return !a.noteOn && b.noteOn;
        });

        const std::int64_t totalFrames = static_cast<std::int64_t>(std::ceil((endBeat * 60.0 / song_.bpm + 4.0) * kSampleRate));
        const bool aiff = format == AudioExportFormat::AiffPcm16;
        const bool float32 = format == AudioExportFormat::WavFloat32;
        const int bitsPerSample = (format == AudioExportFormat::WavPcm24) ? 24 : (float32 ? 32 : 16);
        const int bytesPerSample = bitsPerSample / 8;
        const int blockAlign = bytesPerSample * 2;
        const quint16 waveFormatCode = float32 ? 3 : 1;

        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly)) {
            delete_fluid_synth(synth);
            delete_fluid_settings(settings);
            return false;
        }
        qint64 dataSizeOffset = 0;
        qint64 sampleFramesOffset = -1;
        qint64 soundDataSizeOffset = -1;
        if (aiff) {
            file.write("FORM", 4);
            writeBe32(file, 0);
            file.write("AIFFCOMM", 8);
            writeBe32(file, 18);
            writeBe16(file, 2);
            sampleFramesOffset = file.pos();
            writeBe32(file, 0);
            writeBe16(file, 16);
            const char extendedRate[10] = {0x40, 0x0e, static_cast<char>(0xac), 0x44, 0, 0, 0, 0, 0, 0};
            file.write(extendedRate, 10);
            file.write("SSND", 4);
            soundDataSizeOffset = file.pos();
            writeBe32(file, 0);
            writeBe32(file, 0);
            writeBe32(file, 0);
        } else {
            file.write("RIFF", 4);
            writeLe32(file, 0);
            file.write("WAVEfmt ", 8);
            writeLe32(file, 16);
            writeLe16(file, waveFormatCode);
            writeLe16(file, 2);
            writeLe32(file, kSampleRate);
            writeLe32(file, static_cast<quint32>(kSampleRate * blockAlign));
            writeLe16(file, static_cast<quint16>(blockAlign));
            writeLe16(file, static_cast<quint16>(bitsPerSample));
            if (float32) {
                file.write("fact", 4);
                writeLe32(file, 4);
                sampleFramesOffset = file.pos();
                writeLe32(file, 0);
            }
            file.write("data", 4);
            dataSizeOffset = file.pos();
            writeLe32(file, 0);
        }

        constexpr int blockSize = 512;
        std::vector<float> left(static_cast<std::size_t>(blockSize));
        std::vector<float> right(static_cast<std::size_t>(blockSize));
        QByteArray encodedBlock(blockSize * blockAlign, Qt::Uninitialized);
        std::size_t eventIndex = 0;
        std::int64_t position = 0;
        std::uint64_t dataBytes = 0;
        bool renderOk = true;
        while (position < totalFrames && renderOk) {
            const int blockFrames = static_cast<int>(std::min<std::int64_t>(blockSize, totalFrames - position));
            int offset = 0;
            while (offset < blockFrames) {
                const std::int64_t currentFrame = position + offset;
                while (eventIndex < events.size() && events[eventIndex].frame <= currentFrame) {
                    const RenderEvent &event = events[eventIndex++];
                    if (event.noteOn)
                        fluid_synth_noteon(synth, event.channel, event.pitch, event.velocity);
                    else
                        fluid_synth_noteoff(synth, event.channel, event.pitch);
                }
                const std::int64_t nextEventFrame = eventIndex < events.size() ? events[eventIndex].frame : totalFrames;
                const int untilEvent = static_cast<int>(std::max<std::int64_t>(0, nextEventFrame - currentFrame));
                const int segment = std::min(blockFrames - offset, untilEvent > 0 ? untilEvent : blockFrames - offset);
                if (segment <= 0)
                    continue;
                const int result = fluid_synth_write_float(synth, segment,
                                                           left.data() + offset, 0, 1,
                                                           right.data() + offset, 0, 1);
                if (result != FLUID_OK) {
                    renderOk = false;
                    break;
                }
                offset += segment;
            }
            if (!renderOk)
                break;

            char *destination = encodedBlock.data();
            auto encodeSample = [&](float rawSample) {
                const float sample = std::clamp(rawSample, -1.0F, 1.0F);
                if (bitsPerSample == 16) {
                    const auto value = static_cast<qint16>(std::lrint(sample * 32767.0F));
                    const quint16 raw = static_cast<quint16>(value);
                    if (aiff) {
                        *destination++ = static_cast<char>((raw >> 8U) & 0xffU);
                        *destination++ = static_cast<char>(raw & 0xffU);
                    } else {
                        *destination++ = static_cast<char>(raw & 0xffU);
                        *destination++ = static_cast<char>((raw >> 8U) & 0xffU);
                    }
                } else if (bitsPerSample == 24) {
                    const auto value = static_cast<std::int32_t>(std::lrint(static_cast<double>(sample) * 8388607.0));
                    const quint32 raw = static_cast<quint32>(value);
                    *destination++ = static_cast<char>(raw & 0xffU);
                    *destination++ = static_cast<char>((raw >> 8U) & 0xffU);
                    *destination++ = static_cast<char>((raw >> 16U) & 0xffU);
                } else {
                    quint32 raw = 0;
                    std::memcpy(&raw, &sample, sizeof(raw));
                    raw = qToLittleEndian(raw);
                    std::memcpy(destination, &raw, sizeof(raw));
                    destination += sizeof(raw);
                }
            };
            for (int i = 0; i < blockFrames; ++i) {
                encodeSample(left[static_cast<std::size_t>(i)]);
                encodeSample(right[static_cast<std::size_t>(i)]);
            }
            const qint64 bytesToWrite = static_cast<qint64>(blockFrames) * blockAlign;
            if (file.write(encodedBlock.constData(), bytesToWrite) != bytesToWrite) {
                renderOk = false;
                break;
            }
            dataBytes += static_cast<std::uint64_t>(bytesToWrite);
            position += blockFrames;
        }

        if (renderOk && dataBytes <= std::numeric_limits<quint32>::max() - 64U) {
            if (aiff) {
                file.seek(4);
                writeBe32(file, static_cast<quint32>(file.size() - 8));
                file.seek(sampleFramesOffset);
                writeBe32(file, static_cast<quint32>(totalFrames));
                file.seek(soundDataSizeOffset);
                writeBe32(file, static_cast<quint32>(dataBytes + 8U));
            } else {
                file.seek(4);
                const quint32 extra = float32 ? 12U : 0U;
                writeLe32(file, static_cast<quint32>(36U + extra + dataBytes));
                file.seek(dataSizeOffset);
                writeLe32(file, static_cast<quint32>(dataBytes));
                if (float32) {
                    file.seek(sampleFramesOffset);
                    writeLe32(file, static_cast<quint32>(totalFrames));
                }
            }
            renderOk = file.commit();
        } else {
            renderOk = false;
        }
        if (!renderOk)
            file.cancelWriting();
        delete_fluid_synth(synth);
        delete_fluid_settings(settings);
        return renderOk;
    }

    void exportNotesCsv(const QString &path)
    {
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QMessageBox::critical(this, QStringLiteral("No se pudo exportar CSV"), file.errorString());
            return;
        }
        QByteArray csv;
        csv.append(QStringLiteral("Pista,Instrumento,Nota,Inicio (pulsos),Duración (pulsos),Inicio (s),Duración (s),Velocidad\n").toUtf8());
        auto quoteCsv = [](QString value) {
            value.replace(QLatin1Char('"'), QStringLiteral("\"\""));
            return QStringLiteral("\"%1\"").arg(value);
        };
        for (const Track &track : song_.tracks) {
            const auto preset = std::find_if(presets_.begin(), presets_.end(), [&track](const PresetInfo &entry) {
                return entry.bank == track.bank && entry.preset == track.preset;
            });
            const QString instrument = preset == presets_.end() ? QStringLiteral("Bank %1 / Program %2").arg(track.bank).arg(track.preset) : preset->name;
            for (const Note &note : track.notes) {
                const double startSeconds = note.start * 60.0 / song_.bpm;
                const double durationSeconds = note.length * 60.0 / song_.bpm;
                const QStringList columns = {
                    quoteCsv(track.name), quoteCsv(instrument), quoteCsv(pitchName(note.pitch)),
                    QString::number(note.start, 'f', 4), QString::number(note.length, 'f', 4),
                    QString::number(startSeconds, 'f', 4), QString::number(durationSeconds, 'f', 4),
                    QString::number(note.velocity)
                };
                csv.append(columns.join(QLatin1Char(',')).toUtf8());
                csv.append('\n');
            }
        }
        if (file.write(csv) != csv.size() || !file.commit()) {
            QMessageBox::critical(this, QStringLiteral("No se pudo exportar CSV"), file.errorString());
            return;
        }
        statusBar()->showMessage(QStringLiteral("✅ Lista de notas CSV exportada: %1").arg(QFileInfo(path).fileName()), 4500);
    }

    void exportMidi()
    {
        const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Exportar MIDI"),
                                                          QStringLiteral("Mi canción.mid"),
                                                          QStringLiteral("Archivo MIDI (*.mid *.midi)"));
        if (path.isEmpty())
            return;
        const QString outputPath = (path.endsWith(QStringLiteral(".mid"), Qt::CaseInsensitive) ||
                                    path.endsWith(QStringLiteral(".midi"), Qt::CaseInsensitive)) ? path : path + QStringLiteral(".mid");
        exportMidiTo(outputPath);
    }

    bool exportMidiTo(const QString &outputPath)
    {
        QSaveFile file(outputPath);
        if (!file.open(QIODevice::WriteOnly)) {
            QMessageBox::critical(this, QStringLiteral("No se pudo exportar MIDI"), file.errorString());
            return false;
        }
        QByteArray midi;
        midi.append("MThd", 4);
        appendBe32(midi, 6);
        appendBe16(midi, 1);
        appendBe16(midi, static_cast<quint16>(song_.tracks.size() + 1U));
        appendBe16(midi, static_cast<quint16>(kTicksPerBeat));

        QByteArray conductor;
        const quint32 micros = static_cast<quint32>(std::llround(60000000.0 / song_.bpm));
        conductor.append(static_cast<char>(0x00)); conductor.append(static_cast<char>(0xff));
        conductor.append(static_cast<char>(0x51)); conductor.append(static_cast<char>(0x03));
        conductor.append(static_cast<char>((micros >> 16U) & 0xffU));
        conductor.append(static_cast<char>((micros >> 8U) & 0xffU));
        conductor.append(static_cast<char>(micros & 0xffU));
        conductor.append(static_cast<char>(0x00)); conductor.append(static_cast<char>(0xff));
        conductor.append(static_cast<char>(0x58)); conductor.append(static_cast<char>(0x04));
        conductor.append(static_cast<char>(0x04)); conductor.append(static_cast<char>(0x02));
        conductor.append(static_cast<char>(0x18)); conductor.append(static_cast<char>(0x08));
        conductor.append(static_cast<char>(0x00)); conductor.append(static_cast<char>(0xff));
        conductor.append(static_cast<char>(0x2f)); conductor.append(static_cast<char>(0x00));
        midi.append("MTrk", 4); appendBe32(midi, static_cast<quint32>(conductor.size())); midi.append(conductor);

        for (std::size_t i = 0; i < song_.tracks.size(); ++i) {
            const Track &track = song_.tracks[i];
            const int channel = channelForTrack(i);
            std::vector<MidiEvent> events;
            const int bankMsb = (track.bank >> 7) & 0x7f;
            const int bankLsb = track.bank & 0x7f;
            events.push_back({0, QByteArray(1, static_cast<char>(0xb0 | channel)) + QByteArray(1, static_cast<char>(0)) + QByteArray(1, static_cast<char>(bankMsb)), 0});
            events.push_back({0, QByteArray(1, static_cast<char>(0xb0 | channel)) + QByteArray(1, static_cast<char>(32)) + QByteArray(1, static_cast<char>(bankLsb)), 0});
            events.push_back({0, QByteArray(1, static_cast<char>(0xc0 | channel)) + QByteArray(1, static_cast<char>(track.preset & 0x7f)), 1});
            const int volume = trackIsAudible(song_, i) ? track.volume : 0;
            events.push_back({0, QByteArray(1, static_cast<char>(0xb0 | channel)) + QByteArray(1, static_cast<char>(7)) + QByteArray(1, static_cast<char>(volume)), 1});
            events.push_back({0, QByteArray(1, static_cast<char>(0xb0 | channel)) + QByteArray(1, static_cast<char>(10)) + QByteArray(1, static_cast<char>(track.pan)), 1});
            events.push_back({0, QByteArray(1, static_cast<char>(0xb0 | channel)) + QByteArray(1, static_cast<char>(91)) + QByteArray(1, static_cast<char>(track.reverbSend)), 1});
            events.push_back({0, QByteArray(1, static_cast<char>(0xb0 | channel)) + QByteArray(1, static_cast<char>(93)) + QByteArray(1, static_cast<char>(track.chorusSend)), 1});
            if (trackIsAudible(song_, i)) {
                for (const Note &note : track.notes) {
                    const quint32 onTick = static_cast<quint32>(std::llround(note.start * kTicksPerBeat));
                    const quint32 offTick = static_cast<quint32>(std::llround((note.start + note.length) * kTicksPerBeat));
                    events.push_back({onTick, QByteArray(1, static_cast<char>(0x90 | channel)) + QByteArray(1, static_cast<char>(note.pitch)) + QByteArray(1, static_cast<char>(note.velocity)), 2});
                    events.push_back({offTick, QByteArray(1, static_cast<char>(0x80 | channel)) + QByteArray(1, static_cast<char>(note.pitch)) + QByteArray(1, static_cast<char>(0)), 1});
                }
            }
            std::sort(events.begin(), events.end(), [](const MidiEvent &a, const MidiEvent &b) {
                if (a.tick != b.tick) return a.tick < b.tick;
                return a.order < b.order;
            });
            QByteArray trackData;
            quint32 previousTick = 0;
            for (const MidiEvent &event : events) {
                appendVariableLength(trackData, event.tick - previousTick);
                trackData.append(event.bytes);
                previousTick = event.tick;
            }
            trackData.append(static_cast<char>(0x00)); trackData.append(static_cast<char>(0xff));
            trackData.append(static_cast<char>(0x2f)); trackData.append(static_cast<char>(0x00));
            midi.append("MTrk", 4);
            appendBe32(midi, static_cast<quint32>(trackData.size()));
            midi.append(trackData);
        }
        if (file.write(midi) != midi.size() || !file.commit()) {
            QMessageBox::critical(this, QStringLiteral("No se pudo exportar MIDI"), file.errorString());
            return false;
        }
        statusBar()->showMessage(QStringLiteral("✅ MIDI exportado: %1").arg(QFileInfo(outputPath).fileName()), 4500);
        return true;
    }

    Song song_;
    std::unique_ptr<AudioEngine> audio_;
    QSettings settings_;
    std::vector<PresetInfo> presets_;
    int currentTrack_ = 0;
    QString projectPath_;
    QString audioSoundFontPath_;
    QListWidget *trackList_ = nullptr;
    QLabel *soundFontStatus_ = nullptr;
    QLabel *soundFontName_ = nullptr;
    QLabel *presetCountLabel_ = nullptr;
    QLabel *trackNameLabel_ = nullptr;
    QLabel *instrumentNameLabel_ = nullptr;
    QLabel *masterVolumeValue_ = nullptr;
    QLabel *trackVolumeValue_ = nullptr;
    QLabel *trackPanValue_ = nullptr;
    QLabel *trackReverbValue_ = nullptr;
    QLabel *trackChorusValue_ = nullptr;
    QLabel *selectedNoteLabel_ = nullptr;
    QLabel *noteVelocityValue_ = nullptr;
    QLabel *positionTimeLabel_ = nullptr;
    QLabel *durationTimeLabel_ = nullptr;
    QPushButton *playPauseButton_ = nullptr;
    QPushButton *undoButton_ = nullptr;
    QPushButton *redoButton_ = nullptr;
    QSlider *positionSlider_ = nullptr;
    QSlider *masterVolumeSlider_ = nullptr;
    QSlider *trackVolumeSlider_ = nullptr;
    QSlider *trackPanSlider_ = nullptr;
    QSlider *trackReverbSlider_ = nullptr;
    QSlider *trackChorusSlider_ = nullptr;
    QSlider *noteVelocitySlider_ = nullptr;
    QCheckBox *muteCheck_ = nullptr;
    QCheckBox *soloCheck_ = nullptr;
    QSpinBox *tempoSpin_ = nullptr;
    QCheckBox *loopCheck_ = nullptr;
    QComboBox *snapCombo_ = nullptr;
    QTabWidget *tabs_ = nullptr;
    QScrollArea *mixerScroll_ = nullptr;
    QWidget *mixerContents_ = nullptr;
    QVBoxLayout *mixerRowsLayout_ = nullptr;
    PianoRoll *roll_ = nullptr;
    QTimer playTimer_;
    QElapsedTimer playClock_;
    bool playing_ = false;
    bool paused_ = false;
    bool updatingTransportUi_ = false;
    bool modified_ = false;
    bool needsMigration_ = false;
    double lastBeat_ = -0.001;
    double playbackPositionBeats_ = 0.0;
    double playbackStartBeat_ = 0.0;
    std::vector<Song> undoHistory_;
    std::vector<Song> redoHistory_;
    std::unique_ptr<Song> pendingPianoUndo_;
    QString lastUndoMergeKey_;
    QElapsedTimer undoMergeClock_;
};

} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Lynds Corp Music Studio"));
    QApplication::setOrganizationName(QStringLiteral("Lynds Corp"));
    QApplication::setOrganizationDomain(QStringLiteral("lyndscorp.com"));
    MainWindow window;
    window.show();
    return app.exec();
}
