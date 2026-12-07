#include "ui/piano_roll.h"

#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QSizePolicy>

#include <algorithm>
#include <cmath>

namespace lcms {

namespace {
constexpr int kTopMargin = 34;      // time ruler
constexpr int kKeyWidth = 66;
constexpr int kRowHeight = 15;
constexpr double kBeatWidth = 48.0;
constexpr int kPitchRows = kHighestPitch - kLowestPitch + 1;
}  // namespace

PianoRoll::PianoRoll(Project &project, QWidget *parent)
    : QWidget(parent), m_project(project)
{
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    updateExtent();
    connect(&m_project, &Project::songChanged, this, [this] { refresh(); });
}

const Track *PianoRoll::track() const
{
    const auto &tracks = m_project.song().tracks;
    return (m_track >= 0 && m_track < static_cast<int>(tracks.size())) ? &tracks[static_cast<std::size_t>(m_track)] : nullptr;
}

void PianoRoll::setTrack(int index)
{
    m_track = index;
    m_selected = -1;
    updateExtent();
    update();
    emit selectionChanged();
}

void PianoRoll::setSelectedNote(int index)
{
    m_selected = index;
    update();
    emit selectionChanged();
}

void PianoRoll::refresh()
{
    const Track *t = track();
    if (!t || m_selected >= static_cast<int>(t->notes.size()))
        m_selected = -1;
    updateExtent();
    update();
    emit selectionChanged();
}

void PianoRoll::updateExtent()
{
    const double beats = songLengthBeats(m_project.song()) + 8.0;
    setMinimumSize(kKeyWidth + static_cast<int>(beats * kBeatWidth), kTopMargin + kPitchRows * kRowHeight + 4);
}

double PianoRoll::beatAt(int x) const
{
    return std::max(0.0, (x - kKeyWidth) / kBeatWidth);
}

double PianoRoll::snapped(double beat) const
{
    return std::max(0.0, std::round(beat / m_snap) * m_snap);
}

int PianoRoll::pitchAt(int y) const
{
    const int row = std::clamp((y - kTopMargin) / kRowHeight, 0, kPitchRows - 1);
    return kHighestPitch - row;
}

QRect PianoRoll::noteRect(const Note &note) const
{
    const int x = kKeyWidth + static_cast<int>(std::lround(note.start * kBeatWidth));
    const int y = kTopMargin + (kHighestPitch - note.pitch) * kRowHeight + 2;
    const int w = std::max(12, static_cast<int>(std::lround(note.length * kBeatWidth)) - 2);
    return QRect(x + 1, y, w, kRowHeight - 4);
}

int PianoRoll::noteAt(const QPoint &point) const
{
    const Track *t = track();
    if (!t)
        return -1;
    for (int i = static_cast<int>(t->notes.size()) - 1; i >= 0; --i) {
        if (noteRect(t->notes[static_cast<std::size_t>(i)]).contains(point))
            return i;
    }
    return -1;
}

void PianoRoll::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), QColor("#171d29"));
    const int gridBottom = kTopMargin + kPitchRows * kRowHeight;

    for (int row = 0; row < kPitchRows; ++row) {
        const int pitch = kHighestPitch - row;
        const int y = kTopMargin + row * kRowHeight;
        const int pc = pitch % 12;
        const bool black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
        p.fillRect(QRect(kKeyWidth, y, width() - kKeyWidth, kRowHeight), black ? QColor("#1b2432") : QColor("#202a39"));
        p.fillRect(QRect(0, y, kKeyWidth - 1, kRowHeight), black ? QColor("#303b4d") : QColor("#e4e9f1"));
        p.setPen(black ? QColor("#d4ddeb") : QColor("#334155"));
        p.drawText(QRect(5, y, kKeyWidth - 10, kRowHeight), Qt::AlignVCenter | Qt::AlignRight, pitchName(pitch));
        p.setPen(QColor("#344154"));
        p.drawLine(kKeyWidth, y, width(), y);
    }

    p.fillRect(QRect(0, 0, kKeyWidth, kTopMargin), QColor("#222b3a"));
    p.fillRect(QRect(kKeyWidth, 0, width() - kKeyWidth, kTopMargin), QColor("#202939"));
    const int beatCount = static_cast<int>((width() - kKeyWidth) / kBeatWidth) + 2;
    for (int b = 0; b <= beatCount; ++b) {
        const int x = kKeyWidth + static_cast<int>(std::lround(b * kBeatWidth));
        const bool bar = b % 4 == 0;
        p.setPen(QPen(bar ? QColor("#66758c") : QColor("#354256"), bar ? 1.5 : 1.0));
        p.drawLine(x, kTopMargin, x, gridBottom);
        if (bar) {
            p.setPen(QColor("#d6e0ef"));
            {
                const int barIndex = b / 4;
                QString label = QStringLiteral("Compás %1").arg(barIndex + 1);
                const auto &names = m_project.song().barNames;
                const auto it = names.find(barIndex);
                if (it != names.end() && !it->second.isEmpty())
                    label += QStringLiteral(" · %1").arg(it->second);
                label += QStringLiteral(" · %1 s").arg(beatsToSeconds(b, m_bpm), 0, 'f', 2);
                p.drawText(QRect(x + 5, 2, 320, kTopMargin - 4), Qt::AlignLeft | Qt::AlignVCenter, label);
            }
        }
    }

    if (const Track *t = track()) {
        for (int i = 0; i < static_cast<int>(t->notes.size()); ++i) {
            const Note &note = t->notes[static_cast<std::size_t>(i)];
            const QRect r = noteRect(note);
            const bool selected = i == m_selected;
            const QColor fill = note.muted ? QColor("#4b5563") : t->color;
            QColor edge = selected ? QColor("#ffffff") : (note.muted ? QColor("#9ca3af") : fill.darker(130));
            QPen pen(edge, selected ? 2 : 1);
            if (note.muted)
                pen.setStyle(Qt::DashLine);
            p.setPen(pen);
            p.setBrush(fill);
            p.drawRoundedRect(r, 4, 4);
            if (r.width() > 42) {
                p.setPen(note.muted ? QColor("#cbd5e1") : QColor("#152033"));
                const QString label = pitchName(note.pitch) + (note.muted ? QStringLiteral(" · muda") : QString());
                p.drawText(r.adjusted(5, 0, -3, 0), Qt::AlignVCenter | Qt::AlignLeft, label);
            }
        }
    }

    const int px = kKeyWidth + static_cast<int>(std::lround(m_playhead * kBeatWidth));
    p.setPen(QPen(QColor("#ffcf70"), 2));
    p.drawLine(px, kTopMargin, px, gridBottom);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#ffcf70"));
    p.drawEllipse(QPoint(px, kTopMargin / 2), 5, 5);
}

void PianoRoll::mousePressEvent(QMouseEvent *event)
{
    setFocus();
    m_pressPos = event->position().toPoint();

    if (event->button() == Qt::RightButton) {
        const int hit = noteAt(m_pressPos);
        if (hit >= 0 && hit != m_selected)
            setSelectedNote(hit);
        return;
    }
    if (event->button() != Qt::LeftButton)
        return;

    if (m_pressPos.y() < kTopMargin) {
        m_drag = Drag::Scrub;
        emit seekRequested(beatAt(m_pressPos.x()));
        return;
    }
    if (m_pressPos.x() < kKeyWidth || !track())
        return;

    m_changed = false;
    m_project.beginDrag();
    const int hit = noteAt(m_pressPos);
    const int ti = m_track;
    if (hit >= 0) {
        setSelectedNote(hit);
        m_origin = track()->notes[static_cast<std::size_t>(hit)];
        m_drag = noteRect(m_origin).right() - 8 <= m_pressPos.x() ? Drag::Resize : Drag::Move;
    } else {
        const double start = snapped(beatAt(m_pressPos.x()));
        const int pitch = pitchAt(m_pressPos.y());
        const double snap = m_snap;
        m_project.updateDrag([ti, start, pitch, snap](Song &s) {
            s.tracks[static_cast<std::size_t>(ti)].notes.push_back(Note{pitch, start, snap, 100, false});
        });
        m_selected = static_cast<int>(track()->notes.size()) - 1;
        m_origin = track()->notes[static_cast<std::size_t>(m_selected)];
        m_drag = Drag::Create;
        m_changed = true;
        emit selectionChanged();
    }
    update();
}

void PianoRoll::mouseMoveEvent(QMouseEvent *event)
{
    const QPoint pos = event->position().toPoint();
    if (m_drag == Drag::Scrub) {
        emit seekRequested(beatAt(pos.x()));
        return;
    }
    if (m_drag == Drag::None || !track() || m_selected < 0)
        return;

    const int ti = m_track;
    const int si = m_selected;
    const double dx = (pos.x() - m_pressPos.x()) / kBeatWidth;
    const int dy = pos.y() - m_pressPos.y();
    const Note origin = m_origin;
    const double snap = m_snap;

    switch (m_drag) {
    case Drag::Create: {
        const double length = std::max(snap, snapped(beatAt(pos.x())) - origin.start);
        m_project.updateDrag([ti, si, length](Song &s) { s.tracks[static_cast<std::size_t>(ti)].notes[static_cast<std::size_t>(si)].length = length; });
        break;
    }
    case Drag::Move: {
        const double start = std::max(0.0, snapped(origin.start + dx));
        const int pitch = std::clamp(origin.pitch - static_cast<int>(std::lround(dy / static_cast<double>(kRowHeight))),
                                     kLowestPitch, kHighestPitch);
        m_project.updateDrag([ti, si, start, pitch](Song &s) {
            Note &n = s.tracks[static_cast<std::size_t>(ti)].notes[static_cast<std::size_t>(si)];
            n.start = start;
            n.pitch = pitch;
        });
        break;
    }
    case Drag::Resize: {
        const double length = std::max(snap, snapped(origin.length + dx));
        m_project.updateDrag([ti, si, length](Song &s) { s.tracks[static_cast<std::size_t>(ti)].notes[static_cast<std::size_t>(si)].length = length; });
        break;
    }
    default:
        return;
    }
    m_changed = true;
    updateExtent();
    update();
}

void PianoRoll::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    if (m_drag == Drag::None || m_drag == Drag::Scrub) {
        m_drag = Drag::None;
        return;
    }
    if (m_changed)
        m_project.commitDrag(m_drag == Drag::Create ? QStringLiteral("Añadir nota") : QStringLiteral("Mover o alargar nota"));
    else
        m_project.cancelDrag();
    m_drag = Drag::None;
    m_changed = false;
    updateExtent();
    update();
    emit selectionChanged();
}

void PianoRoll::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && event->position().toPoint().y() < kTopMargin) {
        emit playFromRequested(beatAt(event->position().toPoint().x()));
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void PianoRoll::keyPressEvent(QKeyEvent *event)
{
    switch (event->key()) {
    case Qt::Key_Delete:
    case Qt::Key_Backspace:
        deleteSelectedNote();
        return;
    case Qt::Key_M:
        toggleMuteSelectedNote();
        return;
    case Qt::Key_D:
        if (event->modifiers() & Qt::ControlModifier) {
            duplicateSelectedNote();
            return;
        }
        break;
    default:
        break;
    }
    QWidget::keyPressEvent(event);
}

void PianoRoll::contextMenuEvent(QContextMenuEvent *event)
{
    if (event->pos().y() < kTopMargin) {
        const int bar = static_cast<int>(std::floor(beatAt(event->pos().x()) / 4.0));
        QMenu menu(this);
        menu.addAction(QStringLiteral("Renombrar"), [this, bar] { emit renameBarRequested(bar); });
        menu.addAction(QStringLiteral("Eliminar compás"), [this, bar] { emit barRemoveRequested(bar * 4.0); });
        menu.addAction(QStringLiteral("Añadir compás"), [this, bar] { emit addBarRequested(bar * 4.0); });
        menu.exec(event->globalPos());
        return;
    }
    const int hit = noteAt(event->pos());
    if (hit < 0)
        return;
    setSelectedNote(hit);
    const bool muted = track()->notes[static_cast<std::size_t>(hit)].muted;

    QMenu menu(this);
    menu.addAction(muted ? QStringLiteral("Activar nota") : QStringLiteral("Silenciar nota"),
                   [this] { toggleMuteSelectedNote(); });
    menu.addAction(QStringLiteral("Duplicar nota"), [this] { duplicateSelectedNote(); });
    menu.addSeparator();
    menu.addAction(QStringLiteral("Borrar nota…"), [this] { deleteSelectedNote(); });
    menu.exec(event->globalPos());
}

void PianoRoll::deleteSelectedNote()
{
    const Track *t = track();
    if (!t || m_selected < 0 || m_selected >= static_cast<int>(t->notes.size()))
        return;
    const Note note = t->notes[static_cast<std::size_t>(m_selected)];
    const auto answer = QMessageBox::question(
        this, QStringLiteral("Borrar nota"),
        QStringLiteral("¿Borrar la nota %1 que empieza en %2 s?")
            .arg(pitchName(note.pitch)).arg(beatsToSeconds(note.start, m_bpm), 0, 'f', 2));
    if (answer != QMessageBox::Yes)
        return;

    const int ti = m_track;
    const int si = m_selected;
    m_project.edit(QStringLiteral("Borrar nota"), [ti, si](Song &s) {
        auto &notes = s.tracks[static_cast<std::size_t>(ti)].notes;
        notes.erase(notes.begin() + si);
        return true;
    });
    setSelectedNote(-1);
}

void PianoRoll::toggleMuteSelectedNote()
{
    if (!track() || m_selected < 0)
        return;
    const bool nowMuted = !track()->notes[static_cast<std::size_t>(m_selected)].muted;
    const int ti = m_track;
    const int si = m_selected;
    m_project.edit(nowMuted ? QStringLiteral("Silenciar nota") : QStringLiteral("Activar nota"), [ti, si, nowMuted](Song &s) {
        s.tracks[static_cast<std::size_t>(ti)].notes[static_cast<std::size_t>(si)].muted = nowMuted;
        return true;
    });
}

void PianoRoll::duplicateSelectedNote()
{
    if (!track() || m_selected < 0)
        return;
    const int ti = m_track;
    const int si = m_selected;
    m_project.edit(QStringLiteral("Duplicar nota"), [ti, si](Song &s) {
        auto &notes = s.tracks[static_cast<std::size_t>(ti)].notes;
        Note copy = notes[static_cast<std::size_t>(si)];
        copy.start += copy.length;
        notes.push_back(copy);
        return true;
    });
    setSelectedNote(static_cast<int>(track()->notes.size()) - 1);
}

void PianoRoll::quantizeSelectedNote()
{
    if (!track() || m_selected < 0)
        return;
    const int ti = m_track;
    const int si = m_selected;
    const double snap = m_snap;
    m_project.edit(QStringLiteral("Cuantizar nota"), [ti, si, snap](Song &s) {
        Note &n = s.tracks[static_cast<std::size_t>(ti)].notes[static_cast<std::size_t>(si)];
        n.start = std::max(0.0, std::round(n.start / snap) * snap);
        n.length = std::max(snap, std::round(n.length / snap) * snap);
        return true;
    });
}

void PianoRoll::setSelectedVelocity(int velocity)
{
    if (!track() || m_selected < 0)
        return;
    const int v = std::clamp(velocity, 1, 127);
    const int ti = m_track;
    const int si = m_selected;
    m_project.edit(QStringLiteral("Cambiar velocidad"), [ti, si, v](Song &s) {
        Note &n = s.tracks[static_cast<std::size_t>(ti)].notes[static_cast<std::size_t>(si)];
        if (n.velocity == v)
            return false;
        n.velocity = v;
        return true;
    });
}

}  // namespace lcms
