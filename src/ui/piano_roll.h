#pragma once

#include "model/project.h"

#include <QPoint>
#include <QRect>
#include <QWidget>

#include <algorithm>
#include <set>
#include <utility>
#include <vector>

class QPainter;

namespace lcms {

// Note editor with a horizontal piano-roll view and a vertical, keyboard-style view.
class PianoRoll : public QWidget {
    Q_OBJECT
public:
    explicit PianoRoll(Project &project, QWidget *parent = nullptr);

    void setTrack(int index);
    int trackIndex() const { return m_track; }
    int selectedNote() const { return m_selected; }
    const std::set<int> &selectedNotes() const { return m_selectedNotes; }
    void setSelectedNote(int index);
    void setLightMode(bool light) { m_lightMode = light; update(); }
    void setAlternativeNoteNames(bool enabled) { m_alternativeNoteNames = enabled; update(); }
    void setSnap(double beats) { m_snap = std::max(0.0625, beats); update(); }
    void setPlayhead(double beat) { m_playhead = beat; update(); emit rulerChanged(); }
    void setBpm(double bpm) { m_bpm = bpm; update(); emit rulerChanged(); }
    void setVerticalMode(bool vertical, int viewportWidth = 1100);
    bool verticalMode() const { return m_verticalMode; }
    void paintKeyboardOverlay(QPainter &painter) const;
    int keyboardOverlayHeight() const;
    int keyboardOverlayWidth() const;
    int timeRulerOverlayWidth() const;
    void paintVerticalTimeRuler(QPainter &painter, int verticalScroll, int viewportHeight) const;
    void refresh();

    void deleteSelectedNote();        // asks for confirmation
    void toggleMuteSelectedNote();
    void duplicateSelectedNote();
    void quantizeSelectedNote();
    void setSelectedVelocity(int velocity);

signals:
    void seekRequested(double beat);
    void playFromRequested(double beat);
    void selectionChanged();
    void barRemoveRequested(double barStart);
    void addBarRequested(double barStart);
    void renameBarRequested(int bar);
    void extentChanged();
    void rulerChanged();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    enum class Drag { None, Create, Move, Resize, Scrub };

    const Track *track() const;
    int noteAt(const QPoint &point) const;
    QRect noteRect(const Note &note) const;
    double beatAt(const QPoint &point) const;
    double snapped(double beat) const;
    int pitchAt(const QPoint &point) const;
    double pitchCenterX(int pitch) const;
    bool isTimeRuler(const QPoint &point) const;
    bool isVerticalKeyboardOverlayArea(const QPoint &point) const;
    void updateExtent();
    void paintHorizontal(QPainter &painter);
    void paintVertical(QPainter &painter);
    void setSelection(std::set<int> indices, int primary = -1);
    void toggleNoteSelection(int index);

    Project &m_project;
    int m_track = 0;
    int m_selected = -1;
    std::set<int> m_selectedNotes;
    double m_snap = 0.25;
    double m_playhead = 0.0;
    double m_bpm = 110.0;
    bool m_lightMode = false;
    bool m_alternativeNoteNames = false;
    bool m_verticalMode = false;
    int m_verticalViewportWidth = 1100;
    int m_verticalPitchMin = 21;
    int m_verticalPitchMax = 108;
    double m_pitchStep = 12.0; // Half the width of a white piano key in vertical mode.
    Drag m_drag = Drag::None;
    QPoint m_pressPos;
    double m_dragGrabOffsetX = 0.0;
    Note m_origin;
    std::vector<std::pair<int, Note>> m_dragOrigins;
    bool m_changed = false;
};

}  // namespace lcms
