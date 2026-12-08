#include "ui/piano_roll.h"

#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QSizePolicy>
#include <QWheelEvent>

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
    m_selectedNotes.clear();
    m_dragOrigins.clear();
    updateExtent();
    update();
    emit selectionChanged();
}

void PianoRoll::setSelection(std::set<int> indices, int primary)
{
    const Track *t = track();
    if (!t) {
        indices.clear();
    } else {
        for (auto it = indices.begin(); it != indices.end();) {
            if (*it < 0 || *it >= static_cast<int>(t->notes.size()))
                it = indices.erase(it);
            else
                ++it;
        }
    }

    m_selectedNotes = std::move(indices);
    if (primary >= 0 && m_selectedNotes.count(primary))
        m_selected = primary;
    else
        m_selected = m_selectedNotes.empty() ? -1 : *m_selectedNotes.rbegin();

    update();
    emit selectionChanged();
}

void PianoRoll::setSelectedNote(int index)
{
    std::set<int> selection;
    if (index >= 0)
        selection.insert(index);
    setSelection(std::move(selection), index);
}

void PianoRoll::toggleNoteSelection(int index)
{
    if (index < 0)
        return;

    std::set<int> selection = m_selectedNotes;
    if (selection.count(index))
        selection.erase(index);
    else
        selection.insert(index);
    setSelection(std::move(selection), index);
}

void PianoRoll::refresh()
{
    const Track *t = track();
    if (!t) {
        m_selectedNotes.clear();
        m_selected = -1;
    } else {
        for (auto it = m_selectedNotes.begin(); it != m_selectedNotes.end();) {
            if (*it < 0 || *it >= static_cast<int>(t->notes.size()))
                it = m_selectedNotes.erase(it);
            else
                ++it;
        }
        if (!m_selectedNotes.count(m_selected))
            m_selected = m_selectedNotes.empty() ? -1 : *m_selectedNotes.rbegin();
    }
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
    const QColor canvas = m_lightMode ? QColor("#f8fafc") : QColor("#171d29");
    const QColor naturalRow = m_lightMode ? QColor("#ffffff") : QColor("#202a39");
    const QColor accidentalRow = m_lightMode ? QColor("#f0f3f8") : QColor("#1b2432");
    const QColor naturalKey = m_lightMode ? QColor("#ffffff") : QColor("#e4e9f1");
    const QColor accidentalKey = m_lightMode ? QColor("#dfe6f0") : QColor("#303b4d");
    const QColor naturalText = m_lightMode ? QColor("#26364d") : QColor("#334155");
    const QColor accidentalText = m_lightMode ? QColor("#53647d") : QColor("#d4ddeb");
    const QColor horizontalGrid = m_lightMode ? QColor("#dce4ef") : QColor("#344154");
    const QColor rulerKeys = m_lightMode ? QColor("#e8edf5") : QColor("#222b3a");
    const QColor rulerGrid = m_lightMode ? QColor("#f0f4f9") : QColor("#202939");
    const QColor beatLine = m_lightMode ? QColor("#d4deeb") : QColor("#354256");
    const QColor barLine = m_lightMode ? QColor("#8596ad") : QColor("#66758c");
    const QColor rulerText = m_lightMode ? QColor("#34445c") : QColor("#d6e0ef");
    const QColor selectedEdge = m_lightMode ? QColor("#174f9c") : QColor("#ffffff");
    const QColor mutedText = m_lightMode ? QColor("#475569") : QColor("#cbd5e1");
    const QColor playheadColor = m_lightMode ? QColor("#c56b12") : QColor("#ffcf70");

    p.fillRect(rect(), canvas);
    const int gridBottom = kTopMargin + kPitchRows * kRowHeight;

    for (int row = 0; row < kPitchRows; ++row) {
        const int pitch = kHighestPitch - row;
        const int y = kTopMargin + row * kRowHeight;
        const int pc = pitch % 12;
        const bool black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
        p.fillRect(QRect(kKeyWidth, y, width() - kKeyWidth, kRowHeight),
                   black ? accidentalRow : naturalRow);
        p.fillRect(QRect(0, y, kKeyWidth - 1, kRowHeight), black ? accidentalKey : naturalKey);
        p.setPen(black ? accidentalText : naturalText);
        p.drawText(QRect(5, y, kKeyWidth - 10, kRowHeight), Qt::AlignVCenter | Qt::AlignRight, pitchName(pitch));
        p.setPen(horizontalGrid);
        p.drawLine(kKeyWidth, y, width(), y);
    }

    p.fillRect(QRect(0, 0, kKeyWidth, kTopMargin), rulerKeys);
    p.fillRect(QRect(kKeyWidth, 0, width() - kKeyWidth, kTopMargin), rulerGrid);
    if (m_lightMode) {
        // Alternating, very light measure bands make the timeline easier to
        // follow without reducing the contrast of notes or grid lines.
        const int measureWidth = static_cast<int>(std::lround(4.0 * kBeatWidth));
        const int measureCount = (width() - kKeyWidth + measureWidth - 1) / measureWidth + 1;
        for (int measure = 0; measure < measureCount; ++measure) {
            const int x = kKeyWidth + measure * measureWidth;
            const int bandWidth = std::min(measureWidth, width() - x);
            if (bandWidth <= 0)
                break;
            const QColor band = measure % 2 == 0 ? QColor("#fbfdff") : QColor("#f1f5fa");
            p.fillRect(QRect(x, kTopMargin, bandWidth, gridBottom - kTopMargin), band);
            const QColor rulerBand = measure % 2 == 0 ? QColor("#edf2f8") : QColor("#e5ecf5");
            p.fillRect(QRect(x, 0, bandWidth, kTopMargin), rulerBand);
        }
    }
    const int beatCount = static_cast<int>((width() - kKeyWidth) / kBeatWidth) + 2;
    for (int b = 0; b <= beatCount; ++b) {
        const int x = kKeyWidth + static_cast<int>(std::lround(b * kBeatWidth));
        const bool bar = b % 4 == 0;
        p.setPen(QPen(bar ? barLine : beatLine, bar ? 1.7 : 1.0));
        p.drawLine(x, kTopMargin, x, gridBottom);
        if (bar) {
            p.setPen(rulerText);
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
            const bool selected = m_selectedNotes.count(i) != 0;
            const QColor fill = note.muted ? QColor("#4b5563") : t->color;
            QColor edge = selected ? selectedEdge : (note.muted ? QColor("#9ca3af") : fill.darker(130));
            QPen pen(edge, selected ? 2 : 1);
            if (note.muted)
                pen.setStyle(Qt::DashLine);
            p.setPen(pen);
            p.setBrush(fill);
            p.drawRoundedRect(r, 4, 4);
            if (r.width() > 42) {
                p.setPen(note.muted ? mutedText : QColor("#152033"));
                const QString label = pitchName(note.pitch) + (note.muted ? QStringLiteral(" · muda") : QString());
                p.drawText(r.adjusted(5, 0, -3, 0), Qt::AlignVCenter | Qt::AlignLeft, label);
            }
        }
    }

    const int px = kKeyWidth + static_cast<int>(std::lround(m_playhead * kBeatWidth));
    p.setPen(QPen(playheadColor, 2));
    p.drawLine(px, kTopMargin, px, gridBottom);
    p.setPen(Qt::NoPen);
    p.setBrush(playheadColor);
    p.drawEllipse(QPoint(px, kTopMargin / 2), 5, 5);
}

void PianoRoll::wheelEvent(QWheelEvent *event)
{
    // The piano roll is a horizontal timeline. Route both mouse-wheel and
    // touchpad scrolling to its horizontal scrollbar rather than moving the
    // surrounding page vertically while the pointer is over a measure.
    QScrollArea *scrollArea = nullptr;
    for (QWidget *ancestor = parentWidget(); ancestor; ancestor = ancestor->parentWidget()) {
        scrollArea = qobject_cast<QScrollArea *>(ancestor);
        if (scrollArea)
            break;
    }
    if (!scrollArea) {
        event->ignore();
        return;
    }

    QScrollBar *bar = scrollArea->horizontalScrollBar();
    const QPoint pixel = event->pixelDelta();
    const QPoint angle = event->angleDelta();
    int amount = 0;
    if (!pixel.isNull()) {
        amount = pixel.x() != 0 ? pixel.x() : pixel.y();
    } else {
        const int wheelDelta = angle.x() != 0 ? angle.x() : angle.y();
        amount = (wheelDelta * bar->singleStep()) / 120;
    }

    if (amount != 0)
        bar->setValue(bar->value() - amount);
    event->accept();
}

void PianoRoll::mousePressEvent(QMouseEvent *event)
{
    setFocus();
    m_pressPos = event->position().toPoint();

    if (event->button() == Qt::RightButton) {
        const int hit = noteAt(m_pressPos);
        if (hit >= 0 && !m_selectedNotes.count(hit))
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

    const int hit = noteAt(m_pressPos);
    const bool controlHeld = event->modifiers().testFlag(Qt::ControlModifier);
    if (controlHeld) {
        if (hit >= 0)
            toggleNoteSelection(hit);
        else if (!m_selectedNotes.empty())
            setSelectedNote(-1);
        m_drag = Drag::None;
        return;
    }

    if (hit >= 0) {
        if (!m_selectedNotes.count(hit))
            setSelectedNote(hit);
        else if (m_selected != hit) {
            m_selected = hit;
            update();
            emit selectionChanged();
        }

        m_changed = false;
        m_project.beginDrag();
        m_dragOrigins.clear();
        for (const int index : m_selectedNotes) {
            if (index >= 0 && index < static_cast<int>(track()->notes.size()))
                m_dragOrigins.emplace_back(index, track()->notes[static_cast<std::size_t>(index)]);
        }
        m_origin = track()->notes[static_cast<std::size_t>(hit)];
        m_drag = noteRect(m_origin).right() - 8 <= m_pressPos.x() ? Drag::Resize : Drag::Move;
        update();
        return;
    }

    setSelectedNote(-1);
    m_changed = false;
    m_project.beginDrag();
    const int ti = m_track;
    const double start = snapped(beatAt(m_pressPos.x()));
    const int pitch = pitchAt(m_pressPos.y());
    const double snap = m_snap;
    m_project.updateDrag([ti, start, pitch, snap](Song &s) {
        s.tracks[static_cast<std::size_t>(ti)].notes.push_back(Note{pitch, start, snap, 100, false});
    });
    m_selected = static_cast<int>(track()->notes.size()) - 1;
    m_selectedNotes = {m_selected};
    m_origin = track()->notes[static_cast<std::size_t>(m_selected)];
    m_dragOrigins = {{m_selected, m_origin}};
    m_drag = Drag::Create;
    m_changed = true;
    emit selectionChanged();
    update();
}

void PianoRoll::mouseMoveEvent(QMouseEvent *event)
{
    const QPoint pos = event->position().toPoint();
    if (m_drag == Drag::Scrub) {
        emit seekRequested(beatAt(pos.x()));
        return;
    }
    if (m_drag == Drag::None || !track() || m_dragOrigins.empty())
        return;

    const int ti = m_track;
    const double dx = (pos.x() - m_pressPos.x()) / kBeatWidth;
    const int dy = pos.y() - m_pressPos.y();
    const double snap = m_snap;
    const auto origins = m_dragOrigins;

    switch (m_drag) {
    case Drag::Create: {
        if (origins.empty())
            return;
        const int si = origins.front().first;
        const double length = std::max(snap, snapped(beatAt(pos.x())) - origins.front().second.start);
        m_project.updateDrag([ti, si, length](Song &s) {
            s.tracks[static_cast<std::size_t>(ti)].notes[static_cast<std::size_t>(si)].length = length;
        });
        break;
    }
    case Drag::Move:
        m_project.updateDrag([ti, dx, dy, snap, origins](Song &s) {
            auto &notes = s.tracks[static_cast<std::size_t>(ti)].notes;
            for (const auto &[index, origin] : origins) {
                if (index < 0 || index >= static_cast<int>(notes.size()))
                    continue;
                Note &n = notes[static_cast<std::size_t>(index)];
                n.start = std::max(0.0, std::round((origin.start + dx) / snap) * snap);
                n.pitch = std::clamp(origin.pitch - static_cast<int>(std::lround(dy / static_cast<double>(kRowHeight))),
                                     kLowestPitch, kHighestPitch);
            }
        });
        break;
    case Drag::Resize:
        m_project.updateDrag([ti, dx, snap, origins](Song &s) {
            auto &notes = s.tracks[static_cast<std::size_t>(ti)].notes;
            for (const auto &[index, origin] : origins) {
                if (index < 0 || index >= static_cast<int>(notes.size()))
                    continue;
                notes[static_cast<std::size_t>(index)].length =
                    std::max(snap, std::round((origin.length + dx) / snap) * snap);
            }
        });
        break;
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
    m_dragOrigins.clear();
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
    if (!m_selectedNotes.count(hit))
        setSelectedNote(hit);
    const bool muted = track()->notes[static_cast<std::size_t>(m_selected)].muted;
    const int count = static_cast<int>(m_selectedNotes.size());
    const QString suffix = count > 1 ? QStringLiteral(" (%1 notas)").arg(count) : QString();

    QMenu menu(this);
    menu.addAction((muted ? QStringLiteral("Activar nota") : QStringLiteral("Silenciar nota")) + suffix,
                   [this] { toggleMuteSelectedNote(); });
    menu.addAction((count > 1 ? QStringLiteral("Duplicar notas") : QStringLiteral("Duplicar nota")) + suffix,
                   [this] { duplicateSelectedNote(); });
    menu.addSeparator();
    menu.addAction((count > 1 ? QStringLiteral("Borrar notas…") : QStringLiteral("Borrar nota…")) + suffix,
                   [this] { deleteSelectedNote(); });
    menu.exec(event->globalPos());
}

void PianoRoll::deleteSelectedNote()
{
    const Track *t = track();
    if (!t || m_selectedNotes.empty())
        return;

    const int count = static_cast<int>(m_selectedNotes.size());
    QString description;
    if (count == 1) {
        const Note &note = t->notes[static_cast<std::size_t>(m_selected)];
        description = QStringLiteral("¿Borrar la nota %1 que empieza en %2 s?")
                          .arg(pitchName(note.pitch)).arg(beatsToSeconds(note.start, m_bpm), 0, 'f', 2);
    } else {
        description = QStringLiteral("¿Borrar las %1 notas seleccionadas?").arg(count);
    }
    const auto answer = QMessageBox::question(this, QStringLiteral("Borrar notas"), description);
    if (answer != QMessageBox::Yes)
        return;

    const int ti = m_track;
    const std::vector<int> indices(m_selectedNotes.begin(), m_selectedNotes.end());
    m_selectedNotes.clear();
    m_selected = -1;
    m_project.edit(QStringLiteral("Borrar %1 nota(s)").arg(count), [ti, indices](Song &s) {
        auto &notes = s.tracks[static_cast<std::size_t>(ti)].notes;
        for (auto it = indices.rbegin(); it != indices.rend(); ++it) {
            if (*it >= 0 && *it < static_cast<int>(notes.size()))
                notes.erase(notes.begin() + *it);
        }
        return !indices.empty();
    });
    update();
    emit selectionChanged();
}

void PianoRoll::toggleMuteSelectedNote()
{
    const Track *t = track();
    if (!t || m_selected < 0 || m_selectedNotes.empty())
        return;
    const bool nowMuted = !t->notes[static_cast<std::size_t>(m_selected)].muted;
    const int ti = m_track;
    const std::vector<int> indices(m_selectedNotes.begin(), m_selectedNotes.end());
    m_project.edit(nowMuted ? QStringLiteral("Silenciar notas") : QStringLiteral("Activar notas"),
                   [ti, indices, nowMuted](Song &s) {
        auto &notes = s.tracks[static_cast<std::size_t>(ti)].notes;
        bool changed = false;
        for (const int index : indices) {
            if (index < 0 || index >= static_cast<int>(notes.size()))
                continue;
            Note &note = notes[static_cast<std::size_t>(index)];
            if (note.muted != nowMuted) {
                note.muted = nowMuted;
                changed = true;
            }
        }
        return changed;
    });
}

void PianoRoll::duplicateSelectedNote()
{
    const Track *t = track();
    if (!t || m_selectedNotes.empty())
        return;

    const int ti = m_track;
    const int firstNewIndex = static_cast<int>(t->notes.size());
    const std::vector<int> indices(m_selectedNotes.begin(), m_selectedNotes.end());
    m_project.edit(QStringLiteral("Duplicar notas"), [ti, indices](Song &s) {
        auto &notes = s.tracks[static_cast<std::size_t>(ti)].notes;
        std::vector<Note> copies;
        copies.reserve(indices.size());
        for (const int index : indices) {
            if (index < 0 || index >= static_cast<int>(notes.size()))
                continue;
            Note copy = notes[static_cast<std::size_t>(index)];
            copy.start += copy.length;
            copies.push_back(copy);
        }
        notes.insert(notes.end(), copies.begin(), copies.end());
        return !copies.empty();
    });

    std::set<int> duplicated;
    const int duplicatedCount = static_cast<int>(indices.size());
    for (int i = 0; i < duplicatedCount; ++i)
        duplicated.insert(firstNewIndex + i);
    setSelection(std::move(duplicated), firstNewIndex);
}

void PianoRoll::quantizeSelectedNote()
{
    if (!track() || m_selectedNotes.empty())
        return;
    const int ti = m_track;
    const double snap = m_snap;
    const std::vector<int> indices(m_selectedNotes.begin(), m_selectedNotes.end());
    m_project.edit(QStringLiteral("Cuantizar notas"), [ti, indices, snap](Song &s) {
        auto &notes = s.tracks[static_cast<std::size_t>(ti)].notes;
        bool changed = false;
        for (const int index : indices) {
            if (index < 0 || index >= static_cast<int>(notes.size()))
                continue;
            Note &n = notes[static_cast<std::size_t>(index)];
            const double start = std::max(0.0, std::round(n.start / snap) * snap);
            const double length = std::max(snap, std::round(n.length / snap) * snap);
            if (n.start != start || n.length != length) {
                n.start = start;
                n.length = length;
                changed = true;
            }
        }
        return changed;
    });
}

void PianoRoll::setSelectedVelocity(int velocity)
{
    if (!track() || m_selectedNotes.empty())
        return;
    const int v = std::clamp(velocity, 1, 127);
    const int ti = m_track;
    const std::vector<int> indices(m_selectedNotes.begin(), m_selectedNotes.end());
    m_project.edit(QStringLiteral("Cambiar velocidad de notas"), [ti, indices, v](Song &s) {
        auto &notes = s.tracks[static_cast<std::size_t>(ti)].notes;
        bool changed = false;
        for (const int index : indices) {
            if (index < 0 || index >= static_cast<int>(notes.size()))
                continue;
            Note &n = notes[static_cast<std::size_t>(index)];
            if (n.velocity != v) {
                n.velocity = v;
                changed = true;
            }
        }
        return changed;
    });
}

}  // namespace lcms
