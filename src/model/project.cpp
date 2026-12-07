#include "model/project.h"

namespace lcms {

class SongCommand : public QUndoCommand {
public:
    SongCommand(Project *project, Song before, Song after, const QString &text)
        : QUndoCommand(text), m_project(project), m_before(std::move(before)), m_after(std::move(after)) {}

    void undo() override { m_project->applySong(m_before); }
    void redo() override { m_project->applySong(m_after); }

private:
    Project *m_project;
    Song m_before;
    Song m_after;
};

Project::Project(QObject *parent) : QObject(parent)
{
    m_stack.setUndoLimit(300);
    connect(&m_stack, &QUndoStack::cleanChanged, this,
            [this](bool clean) { emit modifiedChanged(!clean); });
}

void Project::applySong(const Song &song)
{
    m_song = song;
    emit songChanged();
}

void Project::edit(const QString &text, const std::function<bool(Song &)> &fn)
{
    Song after = m_song;
    if (!fn(after))
        return;
    m_stack.push(new SongCommand(this, m_song, std::move(after), text));
}

void Project::beginDrag()
{
    if (m_dragging)
        return;
    m_dragging = true;
    m_dragBefore = m_song;
}

void Project::updateDrag(const std::function<void(Song &)> &fn)
{
    if (!m_dragging)
        return;
    fn(m_song);
    emit songChanged();
}

void Project::commitDrag(const QString &text)
{
    if (!m_dragging)
        return;
    m_dragging = false;
    m_stack.push(new SongCommand(this, m_dragBefore, m_song, text));
}

void Project::cancelDrag()
{
    if (!m_dragging)
        return;
    m_dragging = false;
    m_song = m_dragBefore;
    emit songChanged();
}

void Project::replace(Song song, const QString &filePath)
{
    m_dragging = false;
    m_stack.clear();
    m_song = std::move(song);
    m_filePath = filePath;
    emit songChanged();
}

void Project::markSaved()
{
    m_stack.setClean();
}

}  // namespace lcms
