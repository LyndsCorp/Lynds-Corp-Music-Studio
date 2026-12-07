#pragma once

#include "model/song.h"

#include <QObject>
#include <QString>
#include <QUndoStack>

#include <functional>

namespace lcms {

class Project : public QObject {
    Q_OBJECT
public:
    explicit Project(QObject *parent = nullptr);

    const Song &song() const { return m_song; }
    QUndoStack *undoStack() { return &m_stack; }
    QString filePath() const { return m_filePath; }
    bool isModified() const { return !m_stack.isClean(); }

    // One undoable edit. The callback returns false when it changed nothing.
    void edit(const QString &text, const std::function<bool(Song &)> &fn);

    // Live edits (mouse drags, slider sweeps): applied immediately, stored as ONE undo step on commit.
    void beginDrag();
    void updateDrag(const std::function<void(Song &)> &fn);
    void commitDrag(const QString &text);
    void cancelDrag();
    bool isDragging() const { return m_dragging; }

    // Replaces the whole project (new file / open). Clears the undo history.
    void replace(Song song, const QString &filePath = QString());
    void setFilePath(const QString &path) { m_filePath = path; }
    void markSaved();

signals:
    void songChanged();
    void modifiedChanged(bool modified);

private:
    friend class SongCommand;
    void applySong(const Song &song);

    Song m_song;
    Song m_dragBefore;
    bool m_dragging = false;
    QUndoStack m_stack;
    QString m_filePath;
};

// Undoable change of one track field, e.g. volume, mute, solo or instrument.
template <typename T>
bool setTrackField(Project &project, int index, T Track::*member, T value, const QString &text)
{
    const auto &tracks = project.song().tracks;
    if (index < 0 || index >= static_cast<int>(tracks.size()) || tracks[index].*member == value)
        return false;
    project.edit(text, [=](Song &song) {
        song.tracks[index].*member = value;
        return true;
    });
    return true;
}

}  // namespace lcms
