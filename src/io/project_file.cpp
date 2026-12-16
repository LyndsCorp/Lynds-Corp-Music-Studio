#include "io/project_file.h"

#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSaveFile>

#include <algorithm>
#include <cmath>

namespace lcms {

namespace {

constexpr auto kFormatName = "LyndsCorpMusicStudioProject";

bool integerInRange(const QJsonValue &value, int minimum, int maximum)
{
    if (!value.isDouble())
        return false;
    const double number = value.toDouble();
    return std::isfinite(number) && std::floor(number) == number &&
           number >= minimum && number <= maximum;
}

bool numberInRange(const QJsonValue &value, double minimum, double maximum)
{
    if (!value.isDouble())
        return false;
    const double number = value.toDouble();
    return std::isfinite(number) && number >= minimum && number <= maximum;
}

bool isCanonicalHexColor(const QJsonValue &value)
{
    if (!value.isString())
        return false;
    const QString color = value.toString();
    if (color.size() != 7 || color.front() != QLatin1Char('#'))
        return false;
    for (qsizetype i = 1; i < color.size(); ++i) {
        const ushort ch = color.at(i).unicode();
        const bool digit = ch >= '0' && ch <= '9';
        const bool lowerHex = ch >= 'a' && ch <= 'f';
        const bool upperHex = ch >= 'A' && ch <= 'F';
        if (!digit && !lowerHex && !upperHex)
            return false;
    }
    return true;
}

bool validateV2Project(const QJsonObject &root, QString &error)
{
    if (!numberInRange(root.value(QStringLiteral("bpm")), 30.0, 300.0) ||
        !numberInRange(root.value(QStringLiteral("volume")), 0.0, 1.0) ||
        !root.value(QStringLiteral("loop")).isBool() ||
        !root.value(QStringLiteral("soundfontRelative")).isString() ||
        !root.value(QStringLiteral("soundfontAbsolute")).isString() ||
        !root.value(QStringLiteral("effects")).isObject() ||
        !root.value(QStringLiteral("tracks")).isArray() ||
        !root.value(QStringLiteral("barNames")).isArray()) {
        error = QStringLiteral("El proyecto LCMS v2 no contiene todos los campos principales o tienen tipos incorrectos.");
        return false;
    }

    const QJsonObject effects = root.value(QStringLiteral("effects")).toObject();
    if (!effects.value(QStringLiteral("reverbEnabled")).isBool() ||
        !numberInRange(effects.value(QStringLiteral("reverbRoom")), 0.0, 1.0) ||
        !numberInRange(effects.value(QStringLiteral("reverbDamping")), 0.0, 1.0) ||
        !numberInRange(effects.value(QStringLiteral("reverbWidth")), 0.0, 100.0) ||
        !numberInRange(effects.value(QStringLiteral("reverbLevel")), 0.0, 1.0) ||
        !effects.value(QStringLiteral("chorusEnabled")).isBool() ||
        !integerInRange(effects.value(QStringLiteral("chorusVoices")), 0, 8) ||
        !numberInRange(effects.value(QStringLiteral("chorusLevel")), 0.0, 10.0) ||
        !numberInRange(effects.value(QStringLiteral("chorusSpeed")), 0.1, 5.0) ||
        !numberInRange(effects.value(QStringLiteral("chorusDepth")), 0.0, 21.0)) {
        error = QStringLiteral("El objeto «effects» contiene campos ausentes o valores fuera de rango.");
        return false;
    }

    const QJsonArray tracks = root.value(QStringLiteral("tracks")).toArray();
    if (tracks.isEmpty() || tracks.size() > kMaxTracks) {
        error = QStringLiteral("Un proyecto LCMS v2 debe contener entre 1 y 15 pistas.");
        return false;
    }
    for (qsizetype i = 0; i < tracks.size(); ++i) {
        if (!tracks.at(i).isObject()) {
            error = QStringLiteral("La pista %1 no es un objeto válido.").arg(i + 1);
            return false;
        }
        const QJsonObject track = tracks.at(i).toObject();
        const QJsonValue preset = track.contains(QStringLiteral("preset"))
            ? track.value(QStringLiteral("preset")) : track.value(QStringLiteral("program"));
        if (!track.value(QStringLiteral("name")).isString() ||
            track.value(QStringLiteral("name")).toString().trimmed().isEmpty() ||
            !integerInRange(track.value(QStringLiteral("bank")), 0, 16383) ||
            !integerInRange(preset, 0, 127) ||
            !isCanonicalHexColor(track.value(QStringLiteral("color"))) ||
            !integerInRange(track.value(QStringLiteral("volume")), 0, 127) ||
            !integerInRange(track.value(QStringLiteral("pan")), 0, 127) ||
            !integerInRange(track.value(QStringLiteral("reverbSend")), 0, 127) ||
            !integerInRange(track.value(QStringLiteral("chorusSend")), 0, 127) ||
            !track.value(QStringLiteral("muted")).isBool() ||
            !track.value(QStringLiteral("solo")).isBool() ||
            !track.value(QStringLiteral("notes")).isArray()) {
            error = QStringLiteral("La pista %1 contiene campos ausentes, tipos incorrectos o valores fuera de rango.")
                        .arg(i + 1);
            return false;
        }

        const QJsonArray notes = track.value(QStringLiteral("notes")).toArray();
        for (qsizetype n = 0; n < notes.size(); ++n) {
            if (!notes.at(n).isObject()) {
                error = QStringLiteral("La nota %1 de la pista %2 no es un objeto válido.").arg(n + 1).arg(i + 1);
                return false;
            }
            const QJsonObject note = notes.at(n).toObject();
            if (!integerInRange(note.value(QStringLiteral("pitch")), 0, 127) ||
                !numberInRange(note.value(QStringLiteral("start")), 0.0, 4096.0) ||
                !numberInRange(note.value(QStringLiteral("length")), 0.0625, 256.0) ||
                !integerInRange(note.value(QStringLiteral("velocity")), 1, 127) ||
                !note.value(QStringLiteral("muted")).isBool()) {
                error = QStringLiteral("La nota %1 de la pista %2 contiene campos ausentes o valores fuera de rango.")
                            .arg(n + 1).arg(i + 1);
                return false;
            }
        }
    }

    const QJsonArray barNames = root.value(QStringLiteral("barNames")).toArray();
    for (qsizetype i = 0; i < barNames.size(); ++i) {
        if (!barNames.at(i).isObject()) {
            error = QStringLiteral("La etiqueta de compás %1 no es un objeto válido.").arg(i + 1);
            return false;
        }
        const QJsonObject bar = barNames.at(i).toObject();
        if (!integerInRange(bar.value(QStringLiteral("bar")), 0, 1000000) ||
            !bar.value(QStringLiteral("name")).isString() ||
            bar.value(QStringLiteral("name")).toString().trimmed().isEmpty()) {
            error = QStringLiteral("La etiqueta de compás %1 contiene campos incorrectos.").arg(i + 1);
            return false;
        }
    }
    return true;
}

Effects readEffects(const QJsonObject &fx)
{
    Effects e;
    e.reverbEnabled = fx.value(QStringLiteral("reverbEnabled")).toBool(true);
    e.reverbRoom = std::clamp(fx.value(QStringLiteral("reverbRoom")).toDouble(0.65), 0.0, 1.0);
    e.reverbDamping = std::clamp(fx.value(QStringLiteral("reverbDamping")).toDouble(0.35), 0.0, 1.0);
    e.reverbWidth = std::clamp(fx.value(QStringLiteral("reverbWidth")).toDouble(100.0), 0.0, 100.0);
    e.reverbLevel = std::clamp(fx.value(QStringLiteral("reverbLevel")).toDouble(0.42), 0.0, 1.0);
    e.chorusEnabled = fx.value(QStringLiteral("chorusEnabled")).toBool(true);
    e.chorusVoices = std::clamp(fx.value(QStringLiteral("chorusVoices")).toInt(3), 0, 8);
    e.chorusLevel = std::clamp(fx.value(QStringLiteral("chorusLevel")).toDouble(0.35), 0.0, 10.0);
    e.chorusSpeed = std::clamp(fx.value(QStringLiteral("chorusSpeed")).toDouble(0.25), 0.1, 5.0);
    e.chorusDepth = std::clamp(fx.value(QStringLiteral("chorusDepth")).toDouble(7.0), 0.0, 21.0);
    return e;
}

Track readTrack(const QJsonObject &o)
{
    Track t;
    t.name = o.value(QStringLiteral("name")).toString(QStringLiteral("Pista"));
    t.bank = std::clamp(o.value(QStringLiteral("bank")).toInt(), 0, 16383);
    // Older AI-authored projects commonly used "program" for the GM preset.
    // "preset" is the canonical LCMS field; accept "program" as a compatible alias.
    const QJsonValue presetValue = o.contains(QStringLiteral("preset"))
        ? o.value(QStringLiteral("preset")) : o.value(QStringLiteral("program"));
    t.preset = std::clamp(presetValue.toInt(), 0, 127);
    const QColor color(o.value(QStringLiteral("color")).toString());
    if (color.isValid())
        t.color = color;
    t.volume = std::clamp(o.value(QStringLiteral("volume")).toInt(100), 0, 127);
    t.pan = std::clamp(o.value(QStringLiteral("pan")).toInt(64), 0, 127);
    t.reverbSend = std::clamp(o.value(QStringLiteral("reverbSend")).toInt(75), 0, 127);
    t.chorusSend = std::clamp(o.value(QStringLiteral("chorusSend")).toInt(35), 0, 127);
    t.muted = o.value(QStringLiteral("muted")).toBool(false);
    t.solo = o.value(QStringLiteral("solo")).toBool(false);

    for (const QJsonValue &nv : o.value(QStringLiteral("notes")).toArray()) {
        const QJsonObject n = nv.toObject();
        Note note;
        note.pitch = std::clamp(n.value(QStringLiteral("pitch")).toInt(60), kLowestPitch, kHighestPitch);
        note.start = std::clamp(n.value(QStringLiteral("start")).toDouble(), 0.0, 4096.0);
        note.length = std::clamp(n.value(QStringLiteral("length")).toDouble(1.0), 0.0625, 256.0);
        note.velocity = std::clamp(n.value(QStringLiteral("velocity")).toInt(100), 1, 127);
        note.muted = n.value(QStringLiteral("muted")).toBool(false);
        t.notes.push_back(note);
    }
    return t;
}

}  // namespace

bool readProjectFile(const QString &path, Song &song, QString &soundFontPath, QString &error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = file.errorString();
        return false;
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        error = parseError.errorString();
        return false;
    }

    const QJsonObject root = doc.object();
    const QString format = root.value(QStringLiteral("format")).toString();
    const bool legacy = format == QStringLiteral("SonoraStudioProject");
    if (!legacy && (format != QString::fromLatin1(kFormatName) ||
                    root.value(QStringLiteral("magic")).toString() != QStringLiteral("LCMS"))) {
        error = QStringLiteral("Este archivo no parece un proyecto de Lynds Corp Music Studio.");
        return false;
    }

    // Files created before the version field was written are treated as v2.
    // Explicit versions must be supported; never silently parse a future schema.
    if (!legacy && root.contains(QStringLiteral("version"))) {
        const QJsonValue versionValue = root.value(QStringLiteral("version"));
        if (!integerInRange(versionValue, 2, 2)) {
            error = QStringLiteral("Versión de proyecto LCMS no compatible. Esta versión admite la versión 2.");
            return false;
        }
    }
    if (!legacy && root.contains(QStringLiteral("tracks")) &&
        !root.value(QStringLiteral("tracks")).isArray()) {
        error = QStringLiteral("El campo «tracks» debe ser una lista de pistas.");
        return false;
    }
    if (!legacy && root.contains(QStringLiteral("version")) && !validateV2Project(root, error))
        return false;

    const QDir dir = QFileInfo(path).absoluteDir();
    const QString relative = root.value(QStringLiteral("soundfontRelative")).toString();
    const QString absolute = root.value(QStringLiteral("soundfontAbsolute")).toString();
    soundFontPath.clear();
    const QStringList candidates = {relative.isEmpty() ? QString() : dir.absoluteFilePath(relative), absolute};
    for (const QString &candidate : candidates) {
        if (!candidate.isEmpty() && QFileInfo(candidate).isFile()) {
            soundFontPath = QFileInfo(candidate).canonicalFilePath();
            break;
        }
    }

    Song loaded;
    loaded.bpm = std::clamp(root.value(QStringLiteral("bpm")).toDouble(110.0), 30.0, 300.0);
    loaded.volume = std::clamp(root.value(QStringLiteral("volume")).toDouble(0.72), 0.0, 1.0);
    loaded.loop = root.value(QStringLiteral("loop")).toBool(true);
    loaded.effects = readEffects(root.value(QStringLiteral("effects")).toObject());
    for (const QJsonValue &tv : root.value(QStringLiteral("tracks")).toArray()) {
        if (!tv.isObject() || loaded.tracks.size() >= static_cast<std::size_t>(kMaxTracks))
            continue;
        loaded.tracks.push_back(readTrack(tv.toObject()));
    }
    for (const QJsonValue &bv : root.value(QStringLiteral("barNames")).toArray()) {
        const QJsonObject bo = bv.toObject();
        const QString name = bo.value(QStringLiteral("name")).toString();
        if (!name.isEmpty())
            loaded.barNames[bo.value(QStringLiteral("bar")).toInt()] = name;
    }
    if (loaded.tracks.empty()) {
        Track fallback;
        fallback.name = QStringLiteral("Pista 1");
        loaded.tracks.push_back(fallback);
    }
    song = std::move(loaded);
    return true;
}

bool writeProjectFile(const QString &path, const Song &song, QString &error)
{
    QJsonObject root;
    root[QStringLiteral("magic")] = QStringLiteral("LCMS");
    root[QStringLiteral("format")] = QString::fromLatin1(kFormatName);
    root[QStringLiteral("version")] = 2;
    root[QStringLiteral("bpm")] = song.bpm;
    root[QStringLiteral("volume")] = song.volume;
    root[QStringLiteral("loop")] = song.loop;
    root[QStringLiteral("soundfontAbsolute")] = song.soundFontPath;
    root[QStringLiteral("soundfontRelative")] = song.soundFontPath.isEmpty()
        ? QString() : QFileInfo(path).absoluteDir().relativeFilePath(song.soundFontPath);

    const Effects &fx = song.effects;
    QJsonObject effects;
    effects[QStringLiteral("reverbEnabled")] = fx.reverbEnabled;
    effects[QStringLiteral("reverbRoom")] = fx.reverbRoom;
    effects[QStringLiteral("reverbDamping")] = fx.reverbDamping;
    effects[QStringLiteral("reverbWidth")] = fx.reverbWidth;
    effects[QStringLiteral("reverbLevel")] = fx.reverbLevel;
    effects[QStringLiteral("chorusEnabled")] = fx.chorusEnabled;
    effects[QStringLiteral("chorusVoices")] = fx.chorusVoices;
    effects[QStringLiteral("chorusLevel")] = fx.chorusLevel;
    effects[QStringLiteral("chorusSpeed")] = fx.chorusSpeed;
    effects[QStringLiteral("chorusDepth")] = fx.chorusDepth;
    root[QStringLiteral("effects")] = effects;

    QJsonArray tracks;
    for (const Track &t : song.tracks) {
        QJsonObject to;
        to[QStringLiteral("name")] = t.name;
        to[QStringLiteral("bank")] = t.bank;
        to[QStringLiteral("preset")] = t.preset;
        to[QStringLiteral("color")] = t.color.name();
        to[QStringLiteral("volume")] = t.volume;
        to[QStringLiteral("pan")] = t.pan;
        to[QStringLiteral("reverbSend")] = t.reverbSend;
        to[QStringLiteral("chorusSend")] = t.chorusSend;
        to[QStringLiteral("muted")] = t.muted;
        to[QStringLiteral("solo")] = t.solo;
        QJsonArray notes;
        for (const Note &n : t.notes) {
            QJsonObject no;
            no[QStringLiteral("pitch")] = n.pitch;
            no[QStringLiteral("start")] = n.start;
            no[QStringLiteral("length")] = n.length;
            no[QStringLiteral("velocity")] = n.velocity;
            no[QStringLiteral("muted")] = n.muted;
            notes.append(no);
        }
        to[QStringLiteral("notes")] = notes;
        tracks.append(to);
    }
    root[QStringLiteral("tracks")] = tracks;

    QJsonArray barNames;
    for (const auto &[bar, name] : song.barNames) {
        QJsonObject bo;
        bo[QStringLiteral("bar")] = bar;
        bo[QStringLiteral("name")] = name;
        barNames.append(bo);
    }
    root[QStringLiteral("barNames")] = barNames;

    const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Indented);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        error = file.errorString();
        return false;
    }
    if (file.write(bytes) != bytes.size() || !file.commit()) {
        error = file.errorString();
        return false;
    }
    return true;
}

}  // namespace lcms
