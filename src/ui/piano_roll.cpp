#include "ui/piano_roll.h"

#include <QContextMenuEvent>
#include <QFont>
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
#include <limits>

namespace lcms {

namespace {
constexpr int kTopMargin = 34;
constexpr int kKeyWidth = 66;
constexpr int kTimeRulerWidth = 72;
constexpr int kKeyboardHeight = 82;
constexpr int kRowHeight = 15;
constexpr double kBeatWidth = 48.0;
constexpr int kPitchRows = kHighestPitch - kLowestPitch + 1;

bool isBlackKey(int pitch)
{
    const int pc = ((pitch % 12) + 12) % 12;
    return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}

int whiteKeysBefore(int pitch, int low)
{
    int count = 0;
    for (int current = low; current < pitch; ++current) {
        if (!isBlackKey(current))
            ++count;
    }
    return count;
}

int whiteKeyCount(int low, int high)
{
    return high >= low ? whiteKeysBefore(high + 1, low) : 0;
}

QColor canvasColor(bool light) { return light ? QColor("#f8fafc") : QColor("#171d29"); }
QColor rulerColor(bool light) { return light ? QColor("#e8edf5") : QColor("#222b3a"); }
QColor rulerTextColor(bool light) { return light ? QColor("#34445c") : QColor("#d6e0ef"); }
QColor beatColor(bool light) { return light ? QColor("#d4deeb") : QColor("#354256"); }
QColor barColor(bool light) { return light ? QColor("#8596ad") : QColor("#66758c"); }
QColor playheadColor(bool light) { return light ? QColor("#c56b12") : QColor("#ffcf70"); }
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
    return (m_track >= 0 && m_track < static_cast<int>(tracks.size()))
        ? &tracks[static_cast<std::size_t>(m_track)] : nullptr;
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

void PianoRoll::setVerticalMode(bool vertical, int viewportWidth)
{
    if (m_verticalMode == vertical && !vertical)
        return;
    m_verticalMode = vertical;
    if (vertical) {
        m_verticalViewportWidth = std::max(640, viewportWidth);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    } else {
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
    m_drag = Drag::None;
    m_dragOrigins.clear();
    updateExtent();
    resize(minimumSize());
    update();
}

void PianoRoll::updateExtent()
{
    const double beats = songLengthBeats(m_project.song()) + 8.0;
    if (!m_verticalMode) {
        setMinimumSize(kKeyWidth + static_cast<int>(std::ceil(beats * kBeatWidth)),
                       kTopMargin + kPitchRows * kRowHeight + 4);
        if (width() < minimumWidth() || height() < minimumHeight())
            resize(std::max(width(), minimumWidth()), std::max(height(), minimumHeight()));
    } else {
        // The vertical editor is a real piano keyboard, but showing all 88 keys
        // at once made each note lane unnecessarily narrow. Focus the display on
        // the active track, with at least four octaves and a little room around it.
        if (m_drag == Drag::None) {
            int low = 60;  // C4, used for an empty track
            int high = 71; // B4
            if (const Track *activeTrack = track(); activeTrack && !activeTrack->notes.empty()) {
                low = kHighestPitch;
                high = kLowestPitch;
                for (const Note &note : activeTrack->notes) {
                    low = std::min(low, note.pitch);
                    high = std::max(high, note.pitch);
                }
            }

            const int noteSpan = high - low + 1;
            const int requiredSemitones = std::max(48, noteSpan + 12);
            const int octaveCount = std::clamp((requiredSemitones + 11) / 12, 4, 8);
            const int pitchCount = std::min(88, octaveCount * 12);
            const double centeredLow = low - (pitchCount - noteSpan) / 2.0;
            int pitchMin = static_cast<int>(std::lround(centeredLow / 12.0)) * 12;
            pitchMin = std::clamp(pitchMin, 21, 108 - pitchCount + 1);
            // Prefer starting on a C key so the visible piano has a clean octave boundary.
            pitchMin = std::max(21, (pitchMin / 12) * 12);
            m_verticalPitchMin = pitchMin;
            m_verticalPitchMax = std::min(108, pitchMin + pitchCount - 1);
            if (isBlackKey(m_verticalPitchMax) && m_verticalPitchMax < 108)
                ++m_verticalPitchMax;
        }

        const int visibleWidth = std::max(560, m_verticalViewportWidth - kTimeRulerWidth - 4);
        const int visibleWhiteKeys = whiteKeyCount(m_verticalPitchMin, m_verticalPitchMax);
        // m_pitchStep is half a white-key width: black keys occupy the gaps
        // between white-key centres, as on a physical piano.
        m_pitchStep = std::clamp(static_cast<double>(visibleWidth) /
                                     std::max(1, visibleWhiteKeys * 2),
                                 8.0, 28.0);
        const int contentWidth = kTimeRulerWidth +
            static_cast<int>(std::ceil(visibleWhiteKeys * 2 * m_pitchStep));
        const int contentHeight = kTopMargin +
            static_cast<int>(std::ceil(beats * kBeatWidth)) + kKeyboardHeight;
        setMinimumSize(contentWidth, contentHeight);
        if (width() != minimumWidth() || height() != minimumHeight())
            resize(minimumSize());
    }
    emit extentChanged();
}

double PianoRoll::beatAt(const QPoint &point) const
{
    const double coordinate = m_verticalMode ? point.y() : point.x();
    const double origin = m_verticalMode ? kTopMargin : kKeyWidth;
    return std::max(0.0, (coordinate - origin) / kBeatWidth);
}

double PianoRoll::snapped(double beat) const
{
    return std::max(0.0, std::round(beat / m_snap) * m_snap);
}

double PianoRoll::pitchCenterX(int pitch) const
{
    pitch = std::clamp(pitch, m_verticalPitchMin, m_verticalPitchMax);
    const int whiteIndex = whiteKeysBefore(pitch, m_verticalPitchMin);
    const double keyUnits = isBlackKey(pitch) ? 2.0 * whiteIndex : 2.0 * whiteIndex + 1.0;
    return kTimeRulerWidth + keyUnits * m_pitchStep;
}

int PianoRoll::pitchAt(const QPoint &point) const
{
    if (m_verticalMode) {
        int closestPitch = m_verticalPitchMin;
        double closestDistance = std::numeric_limits<double>::max();
        for (int pitch = m_verticalPitchMin; pitch <= m_verticalPitchMax; ++pitch) {
            const double distance = std::abs(point.x() - pitchCenterX(pitch));
            if (distance < closestDistance) {
                closestDistance = distance;
                closestPitch = pitch;
            }
        }
        return closestPitch;
    }
    const int row = std::clamp((point.y() - kTopMargin) / kRowHeight, 0, kPitchRows - 1);
    return kHighestPitch - row;
}

bool PianoRoll::isTimeRuler(const QPoint &point) const
{
    if (!m_verticalMode)
        return point.y() < kTopMargin;

    for (QWidget *ancestor = parentWidget(); ancestor; ancestor = ancestor->parentWidget()) {
        if (auto *scrollArea = qobject_cast<QScrollArea *>(ancestor)) {
            const QPoint viewportPoint =
                scrollArea->viewport()->mapFromGlobal(mapToGlobal(point));
            const int rulerBottom = scrollArea->viewport()->height() - kKeyboardHeight;
            return viewportPoint.x() < kTimeRulerWidth && viewportPoint.y() < rulerBottom;
        }
    }
    return point.x() < kTimeRulerWidth;
}

bool PianoRoll::isVerticalKeyboardOverlayArea(const QPoint &point) const
{
    if (!m_verticalMode)
        return false;

    for (QWidget *ancestor = parentWidget(); ancestor; ancestor = ancestor->parentWidget()) {
        if (auto *scrollArea = qobject_cast<QScrollArea *>(ancestor)) {
            const QPoint viewportPoint =
                scrollArea->viewport()->mapFromGlobal(mapToGlobal(point));
            return viewportPoint.y() >= scrollArea->viewport()->height() - kKeyboardHeight;
        }
    }
    return point.y() >= height() - kKeyboardHeight;
}

QRect PianoRoll::noteRect(const Note &note) const
{
    if (!m_verticalMode) {
        const int x = kKeyWidth + static_cast<int>(std::lround(note.start * kBeatWidth));
        const int y = kTopMargin + (kHighestPitch - note.pitch) * kRowHeight + 2;
        const int w = std::max(12, static_cast<int>(std::lround(note.length * kBeatWidth)) - 2);
        return QRect(x + 1, y, w, kRowHeight - 4);
    }

    const int pitch = std::clamp(note.pitch, m_verticalPitchMin, m_verticalPitchMax);
    const bool black = isBlackKey(pitch);
    const double center = pitchCenterX(pitch);
    const double noteWidth = m_pitchStep * (black ? 1.16 : 1.84);
    const int w = std::max(5, static_cast<int>(std::lround(noteWidth)));
    const int x = static_cast<int>(std::lround(center - w / 2.0));
    const int y = kTopMargin + static_cast<int>(std::lround(note.start * kBeatWidth)) + 1;
    const int h = std::max(8, static_cast<int>(std::lround(note.length * kBeatWidth)) - 2);
    return QRect(x, y, w, h);
}

int PianoRoll::noteAt(const QPoint &point) const
{
    const Track *t = track();
    if (!t)
        return -1;
    for (int pass = 0; pass < (m_verticalMode ? 2 : 1); ++pass) {
        for (int i = static_cast<int>(t->notes.size()) - 1; i >= 0; --i) {
            const Note &note = t->notes[static_cast<std::size_t>(i)];
            if (m_verticalMode && isBlackKey(note.pitch) != (pass == 0))
                continue;
            if (noteRect(note).contains(point))
                return i;
        }
    }
    return -1;
}

int PianoRoll::keyboardOverlayHeight() const
{
    return m_verticalMode ? kKeyboardHeight : height();
}

int PianoRoll::keyboardOverlayWidth() const
{
    return m_verticalMode ? width() : kKeyWidth;
}

int PianoRoll::timeRulerOverlayWidth() const
{
    return kTimeRulerWidth;
}

void PianoRoll::paintKeyboardOverlay(QPainter &p) const
{
    const QColor canvas = canvasColor(m_lightMode);
    const QColor ruler = rulerColor(m_lightMode);
    const QColor naturalKey = m_lightMode ? QColor("#ffffff") : QColor("#e4e9f1");
    const QColor blackKey = m_lightMode ? QColor("#303b4d") : QColor("#101722");
    const QColor naturalText = m_lightMode ? QColor("#26364d") : QColor("#334155");
    const QColor blackText = m_lightMode ? QColor("#f8fafc") : QColor("#e2e8f0");
    const QColor line = m_lightMode ? QColor("#b9c6d8") : QColor("#0d1420");

    if (!m_verticalMode) {
        p.fillRect(QRect(0, 0, kKeyWidth, kTopMargin), ruler);
        for (int row = 0; row < kPitchRows; ++row) {
            const int pitch = kHighestPitch - row;
            const int y = kTopMargin + row * kRowHeight;
            const bool black = isBlackKey(pitch);
            p.fillRect(QRect(0, y, kKeyWidth - 1, kRowHeight), black ? blackKey : naturalKey);
            p.setPen(black ? blackText : naturalText);
            p.drawText(QRect(5, y, kKeyWidth - 10, kRowHeight),
                       Qt::AlignVCenter | Qt::AlignRight, pitchName(pitch, m_alternativeNoteNames));
            p.setPen(line);
            p.drawLine(0, y + kRowHeight - 1, kKeyWidth - 1, y + kRowHeight - 1);
        }
        return;
    }

    p.fillRect(rect(), canvas);
    p.fillRect(QRect(0, 0, width(), kKeyboardHeight), ruler);
    const int baseY = 0;
    const int whiteHeight = kKeyboardHeight - 2;
    QFont keyFont = p.font();
    keyFont.setPointSize(std::clamp(static_cast<int>(std::lround(m_pitchStep * 0.32)), 6, 9));
    p.setFont(keyFont);
    for (int pitch = m_verticalPitchMin; pitch <= m_verticalPitchMax; ++pitch) {
        if (isBlackKey(pitch))
            continue;
        const int whiteIndex = whiteKeysBefore(pitch, m_verticalPitchMin);
        const int x = kTimeRulerWidth +
            static_cast<int>(std::lround(2.0 * whiteIndex * m_pitchStep));
        const int w = std::max(1, static_cast<int>(std::ceil(2.0 * m_pitchStep)));
        p.fillRect(QRect(x, baseY, w, whiteHeight), naturalKey);
        p.setPen(line);
        p.drawRect(QRect(x, baseY, w, whiteHeight));
        QString label = pitchName(pitch, m_alternativeNoteNames);
        if (pitch % 12 != 0)
            label.chop(1); // Keep the keyboard readable; C keys also show the octave.
        p.setPen(naturalText);
        p.drawText(QRect(x + 1, baseY + whiteHeight - 19, w - 2, 16),
                   Qt::AlignHCenter | Qt::AlignVCenter, label);
    }
    const int blackHeight = static_cast<int>(std::lround(kKeyboardHeight * 0.62));
    const int blackWidth = std::max(4, static_cast<int>(std::lround(m_pitchStep * 1.16)));
    for (int pitch = m_verticalPitchMin; pitch <= m_verticalPitchMax; ++pitch) {
        if (!isBlackKey(pitch))
            continue;
        const int whiteIndex = whiteKeysBefore(pitch, m_verticalPitchMin);
        const int centerX = kTimeRulerWidth +
            static_cast<int>(std::lround(2.0 * whiteIndex * m_pitchStep));
        const int x = centerX - blackWidth / 2;
        p.fillRect(QRect(x, baseY, blackWidth, blackHeight), blackKey);
        p.setPen(line);
        p.drawRect(QRect(x, baseY, blackWidth, blackHeight));
        QString label = pitchName(pitch, m_alternativeNoteNames);
        label.chop(1); // The key itself shows the pitch class; octave is shown on C keys.
        p.setPen(blackText);
        p.drawText(QRect(x, baseY + blackHeight - 16, blackWidth, 14),
                   Qt::AlignHCenter | Qt::AlignVCenter, label);
    }
}

void PianoRoll::paintHorizontal(QPainter &p)
{
    const QColor canvas = canvasColor(m_lightMode);
    const QColor naturalRow = m_lightMode ? QColor("#ffffff") : QColor("#202a39");
    const QColor accidentalRow = m_lightMode ? QColor("#f0f3f8") : QColor("#1b2432");
    const QColor gridLine = m_lightMode ? QColor("#dce4ef") : QColor("#344154");
    const QColor rulerGrid = m_lightMode ? QColor("#f0f4f9") : QColor("#202939");
    const QColor beatLine = beatColor(m_lightMode);
    const QColor barLine = barColor(m_lightMode);
    const QColor rulerText = rulerTextColor(m_lightMode);
    const QColor selectedEdge = m_lightMode ? QColor("#174f9c") : QColor("#ffffff");
    const QColor mutedText = m_lightMode ? QColor("#475569") : QColor("#cbd5e1");

    p.fillRect(rect(), canvas);
    const int gridBottom = kTopMargin + kPitchRows * kRowHeight;
    for (int row = 0; row < kPitchRows; ++row) {
        const int pitch = kHighestPitch - row;
        const int y = kTopMargin + row * kRowHeight;
        p.fillRect(QRect(kKeyWidth, y, width() - kKeyWidth, kRowHeight),
                   isBlackKey(pitch) ? accidentalRow : naturalRow);
        p.setPen(gridLine);
        p.drawLine(kKeyWidth, y, width(), y);
    }

    p.fillRect(QRect(kKeyWidth, 0, width() - kKeyWidth, kTopMargin), rulerGrid);
    const int measureWidth = static_cast<int>(std::lround(4.0 * kBeatWidth));
    const int measureCount = (width() - kKeyWidth + measureWidth - 1) / measureWidth + 1;
    for (int measure = 0; measure < measureCount; ++measure) {
        const int x = kKeyWidth + measure * measureWidth;
        const int bandWidth = std::min(measureWidth, width() - x);
        if (bandWidth <= 0)
            break;
        if (m_lightMode) {
            p.fillRect(QRect(x, kTopMargin, bandWidth, gridBottom - kTopMargin),
                       measure % 2 == 0 ? QColor("#fbfdff") : QColor("#f1f5fa"));
            p.fillRect(QRect(x, 0, bandWidth, kTopMargin),
                       measure % 2 == 0 ? QColor("#edf2f8") : QColor("#e5ecf5"));
        }
        const int barX = x;
        p.setPen(QPen(barLine, 1.7));
        p.drawLine(barX, kTopMargin, barX, gridBottom);
        const int barIndex = measure;
        QString label = QStringLiteral("Compás %1").arg(barIndex + 1);
        const auto &names = m_project.song().barNames;
        const auto it = names.find(barIndex);
        if (it != names.end() && !it->second.isEmpty())
            label += QStringLiteral(" · %1").arg(it->second);
        label += QStringLiteral(" · %1 s").arg(beatsToSeconds(barIndex * 4.0, m_bpm), 0, 'f', 2);
        p.setPen(rulerText);
        p.drawText(QRect(barX + 5, 2, 320, kTopMargin - 4), Qt::AlignLeft | Qt::AlignVCenter, label);
    }
    const int beatCount = static_cast<int>((width() - kKeyWidth) / kBeatWidth) + 2;
    for (int beat = 1; beat < beatCount; ++beat) {
        if (beat % 4 == 0)
            continue;
        const int x = kKeyWidth + static_cast<int>(std::lround(beat * kBeatWidth));
        p.setPen(QPen(beatLine, 1.0));
        p.drawLine(x, kTopMargin, x, gridBottom);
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
                const QString label = pitchName(note.pitch, m_alternativeNoteNames) + (note.muted ? QStringLiteral(" · muda") : QString());
                p.drawText(r.adjusted(5, 0, -3, 0), Qt::AlignVCenter | Qt::AlignLeft, label);
            }
        }
    }

    const int px = kKeyWidth + static_cast<int>(std::lround(m_playhead * kBeatWidth));
    p.setPen(QPen(playheadColor(m_lightMode), 2));
    p.drawLine(px, kTopMargin, px, gridBottom);
    p.setPen(Qt::NoPen);
    p.setBrush(playheadColor(m_lightMode));
    p.drawEllipse(QPoint(px, kTopMargin / 2), 5, 5);
}

void PianoRoll::paintVertical(QPainter &p)
{
    const QColor canvas = canvasColor(m_lightMode);
    const QColor naturalColumn = m_lightMode ? QColor("#ffffff") : QColor("#202a39");
    const QColor accidentalColumn = m_lightMode ? QColor("#f0f3f8") : QColor("#1b2432");
    const QColor gridLine = m_lightMode ? QColor("#dce4ef") : QColor("#344154");
    const QColor ruler = rulerColor(m_lightMode);
    const QColor rulerText = rulerTextColor(m_lightMode);
    const QColor beatLine = beatColor(m_lightMode);
    const QColor barLine = barColor(m_lightMode);
    const QColor selectedEdge = m_lightMode ? QColor("#174f9c") : QColor("#ffffff");
    const QColor mutedText = m_lightMode ? QColor("#475569") : QColor("#cbd5e1");

    p.fillRect(rect(), canvas);
    p.fillRect(QRect(0, 0, kTimeRulerWidth, height()), ruler);
    const int gridRight = width();
    const int gridBottom = std::max(kTopMargin, height() - kKeyboardHeight);

    for (int pitch = m_verticalPitchMin; pitch <= m_verticalPitchMax; ++pitch) {
        if (isBlackKey(pitch))
            continue;
        const int whiteIndex = whiteKeysBefore(pitch, m_verticalPitchMin);
        const int x = kTimeRulerWidth +
            static_cast<int>(std::lround(2.0 * whiteIndex * m_pitchStep));
        const int cellWidth = std::max(1, static_cast<int>(std::ceil(2.0 * m_pitchStep)));
        p.fillRect(QRect(x, kTopMargin, cellWidth, gridBottom - kTopMargin), naturalColumn);
        p.setPen(gridLine);
        p.drawLine(x, kTopMargin, x, gridBottom);
    }
    // Black-key lanes sit between white-key centres, matching the piano below.
    const int blackLaneWidth = std::max(4, static_cast<int>(std::lround(m_pitchStep * 1.16)));
    for (int pitch = m_verticalPitchMin; pitch <= m_verticalPitchMax; ++pitch) {
        if (!isBlackKey(pitch))
            continue;
        const int whiteIndex = whiteKeysBefore(pitch, m_verticalPitchMin);
        const int centerX = kTimeRulerWidth +
            static_cast<int>(std::lround(2.0 * whiteIndex * m_pitchStep));
        const int x = centerX - blackLaneWidth / 2;
        p.fillRect(QRect(x, kTopMargin, blackLaneWidth, gridBottom - kTopMargin), accidentalColumn);
        p.setPen(gridLine);
        p.drawLine(x, kTopMargin, x, gridBottom);
        p.drawLine(x + blackLaneWidth, kTopMargin, x + blackLaneWidth, gridBottom);
    }

    const int beatCount = std::max(0, static_cast<int>((gridBottom - kTopMargin) / kBeatWidth) + 2);
    for (int beat = 0; beat <= beatCount; ++beat) {
        const int y = kTopMargin + static_cast<int>(std::lround(beat * kBeatWidth));
        if (y > gridBottom)
            break;
        const bool bar = beat % 4 == 0;
        p.setPen(QPen(bar ? barLine : beatLine, bar ? 1.7 : 1.0));
        p.drawLine(kTimeRulerWidth, y, gridRight, y);
        if (bar) {
            const int barIndex = beat / 4;
            QString label = QStringLiteral("Compás %1").arg(barIndex + 1);
            const auto &names = m_project.song().barNames;
            const auto it = names.find(barIndex);
            if (it != names.end() && !it->second.isEmpty())
                label += QStringLiteral("\n%1").arg(it->second);
            label += QStringLiteral("\n%1 s").arg(beatsToSeconds(beat, m_bpm), 0, 'f', 2);
            p.setPen(rulerText);
            p.drawText(QRect(4, y + 3, kTimeRulerWidth - 8, 42),
                       Qt::AlignLeft | Qt::AlignTop, label);
        }
    }

    if (const Track *t = track()) {
        p.save();
        p.setClipRect(QRect(kTimeRulerWidth, kTopMargin, gridRight - kTimeRulerWidth,
                            gridBottom - kTopMargin));
        for (int pass = 0; pass < 2; ++pass) {
            for (int i = 0; i < static_cast<int>(t->notes.size()); ++i) {
                const Note &note = t->notes[static_cast<std::size_t>(i)];
                if (isBlackKey(note.pitch) != (pass == 1))
                    continue;
                const QRect r = noteRect(note);
                const bool selected = m_selectedNotes.count(i) != 0;
                const QColor fill = note.muted ? QColor("#4b5563") : t->color;
                QColor edge = selected ? selectedEdge : (note.muted ? QColor("#9ca3af") : fill.darker(130));
                QPen pen(edge, selected ? 2 : 1);
                if (note.muted)
                    pen.setStyle(Qt::DashLine);
                p.setPen(pen);
                p.setBrush(fill);
                p.drawRoundedRect(r, 3, 3);
                if (r.height() > 38 && r.width() > 22) {
                    p.setPen(note.muted ? mutedText : QColor("#152033"));
                    p.drawText(r.adjusted(1, 4, -1, -3), Qt::AlignHCenter | Qt::AlignTop,
                               pitchName(note.pitch, m_alternativeNoteNames));
                }
            }
        }
        p.restore();
    }

    const int py = kTopMargin + static_cast<int>(std::lround(m_playhead * kBeatWidth));
    p.setPen(QPen(playheadColor(m_lightMode), 2));
    p.drawLine(kTimeRulerWidth, py, gridRight, py);
    p.setPen(Qt::NoPen);
    p.setBrush(playheadColor(m_lightMode));
    p.drawEllipse(QPoint(kTimeRulerWidth / 2, py), 5, 5);
}

void PianoRoll::paintVerticalTimeRuler(QPainter &p, int verticalScroll,
                                      int viewportHeight) const
{
    if (!m_verticalMode)
        return;

    const QRect rulerRect(0, 0, kTimeRulerWidth, viewportHeight);
    p.fillRect(rulerRect, rulerColor(m_lightMode));

    const double firstVisibleBeat = (verticalScroll - kTopMargin) / kBeatWidth;
    const double lastVisibleBeat =
        (verticalScroll + viewportHeight - kTopMargin) / kBeatWidth;
    const int firstBeat = std::max(0, static_cast<int>(std::floor(firstVisibleBeat)));
    const int lastBeat = std::max(firstBeat, static_cast<int>(std::ceil(lastVisibleBeat)));
    const QColor beatLine = beatColor(m_lightMode);
    const QColor barLine = barColor(m_lightMode);
    const QColor rulerText = rulerTextColor(m_lightMode);

    for (int beat = firstBeat; beat <= lastBeat; ++beat) {
        const int y = kTopMargin + static_cast<int>(std::lround(beat * kBeatWidth)) - verticalScroll;
        if (y < 0 || y > viewportHeight)
            continue;
        const bool bar = beat % 4 == 0;
        p.setPen(QPen(bar ? barLine : beatLine, bar ? 1.7 : 1.0));
        p.drawLine(0, y, kTimeRulerWidth, y);
        if (bar) {
            const int barIndex = beat / 4;
            QString label = QStringLiteral("Compás %1").arg(barIndex + 1);
            const auto &names = m_project.song().barNames;
            const auto it = names.find(barIndex);
            if (it != names.end() && !it->second.isEmpty())
                label += QStringLiteral("\n%1").arg(it->second);
            label += QStringLiteral("\n%1 s")
                         .arg(beatsToSeconds(beat, m_bpm), 0, 'f', 2);
            p.setPen(rulerText);
            p.drawText(QRect(4, y + 3, kTimeRulerWidth - 8, 42),
                       Qt::AlignLeft | Qt::AlignTop, label);
        }
    }

    const int playheadY = kTopMargin + static_cast<int>(std::lround(m_playhead * kBeatWidth))
        - verticalScroll;
    if (playheadY >= 0 && playheadY <= viewportHeight) {
        p.setPen(QPen(playheadColor(m_lightMode), 2));
        p.drawLine(0, playheadY, kTimeRulerWidth, playheadY);
        p.setPen(Qt::NoPen);
        p.setBrush(playheadColor(m_lightMode));
        p.drawEllipse(QPoint(kTimeRulerWidth / 2, playheadY), 5, 5);
    }
}

void PianoRoll::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    if (m_verticalMode)
        paintVertical(painter);
    else
        paintHorizontal(painter);
}

void PianoRoll::wheelEvent(QWheelEvent *event)
{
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

    const QPoint pixel = event->pixelDelta();
    const QPoint angle = event->angleDelta();
    int amount = 0;
    if (!pixel.isNull()) {
        amount = m_verticalMode
            ? (pixel.y() != 0 ? pixel.y() : pixel.x())
            : (pixel.x() != 0 ? pixel.x() : pixel.y());
    } else {
        const int wheelDelta = m_verticalMode
            ? (angle.y() != 0 ? angle.y() : angle.x())
            : (angle.x() != 0 ? angle.x() : angle.y());
        QScrollBar *bar = m_verticalMode ? scrollArea->verticalScrollBar() : scrollArea->horizontalScrollBar();
        amount = (wheelDelta * bar->singleStep()) / 120;
    }

    QScrollBar *bar = m_verticalMode ? scrollArea->verticalScrollBar() : scrollArea->horizontalScrollBar();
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

    if (isTimeRuler(m_pressPos)) {
        m_drag = Drag::Scrub;
        emit seekRequested(beatAt(m_pressPos));
        return;
    }
    if ((!m_verticalMode && m_pressPos.x() < kKeyWidth) ||
        isVerticalKeyboardOverlayArea(m_pressPos) || !track())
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
        m_dragGrabOffsetX = m_verticalMode ? m_pressPos.x() - pitchCenterX(m_origin.pitch) : 0.0;
        const QRect r = noteRect(m_origin);
        const bool onResizeEdge = m_verticalMode ? (r.bottom() - 8 <= m_pressPos.y())
                                                  : (r.right() - 8 <= m_pressPos.x());
        m_drag = onResizeEdge ? Drag::Resize : Drag::Move;
        update();
        return;
    }

    setSelectedNote(-1);
    m_changed = false;
    m_project.beginDrag();
    const int ti = m_track;
    const double start = snapped(beatAt(m_pressPos));
    const int pitch = pitchAt(m_pressPos);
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
        emit seekRequested(beatAt(pos));
        return;
    }
    if (m_drag == Drag::None || !track() || m_dragOrigins.empty())
        return;

    const int ti = m_track;
    const double beatDelta = m_verticalMode
        ? (pos.y() - m_pressPos.y()) / kBeatWidth
        : (pos.x() - m_pressPos.x()) / kBeatWidth;
    const double pitchDelta = m_verticalMode
        ? pitchAt(QPoint(static_cast<int>(std::lround(pos.x() - m_dragGrabOffsetX)), pos.y())) -
              m_origin.pitch
        : -(pos.y() - m_pressPos.y()) / static_cast<double>(kRowHeight);
    const double snap = m_snap;
    const auto origins = m_dragOrigins;

    switch (m_drag) {
    case Drag::Create: {
        if (origins.empty())
            return;
        const int si = origins.front().first;
        const double length = std::max(snap, snapped(beatAt(pos)) - origins.front().second.start);
        m_project.updateDrag([ti, si, length](Song &s) {
            s.tracks[static_cast<std::size_t>(ti)].notes[static_cast<std::size_t>(si)].length = length;
        });
        break;
    }
    case Drag::Move:
        m_project.updateDrag([ti, beatDelta, pitchDelta, snap, origins](Song &s) {
            auto &notes = s.tracks[static_cast<std::size_t>(ti)].notes;
            for (const auto &[index, origin] : origins) {
                if (index < 0 || index >= static_cast<int>(notes.size()))
                    continue;
                Note &n = notes[static_cast<std::size_t>(index)];
                n.start = std::max(0.0, std::round((origin.start + beatDelta) / snap) * snap);
                n.pitch = std::clamp(origin.pitch + static_cast<int>(std::lround(pitchDelta)),
                                     kLowestPitch, kHighestPitch);
            }
        });
        break;
    case Drag::Resize:
        m_project.updateDrag([ti, beatDelta, snap, origins](Song &s) {
            auto &notes = s.tracks[static_cast<std::size_t>(ti)].notes;
            for (const auto &[index, origin] : origins) {
                if (index < 0 || index >= static_cast<int>(notes.size()))
                    continue;
                notes[static_cast<std::size_t>(index)].length =
                    std::max(snap, std::round((origin.length + beatDelta) / snap) * snap);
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
    const QPoint pos = event->position().toPoint();
    if (event->button() == Qt::LeftButton && isTimeRuler(pos)) {
        emit playFromRequested(beatAt(pos));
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
    if (isVerticalKeyboardOverlayArea(event->pos()))
        return;
    if (isTimeRuler(event->pos())) {
        const int bar = static_cast<int>(std::floor(beatAt(event->pos()) / 4.0));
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
                          .arg(pitchName(note.pitch, m_alternativeNoteNames)).arg(beatsToSeconds(note.start, m_bpm), 0, 'f', 2);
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
