#pragma once

#include "model/project.h"

#include <QScrollArea>

class QSlider;
class QVBoxLayout;

namespace lcms {

// One row per track: volume, pan, sends, mute and solo. Drags are one undo step.
class MixerView : public QScrollArea {
    Q_OBJECT
public:
    explicit MixerView(Project &project, QWidget *parent = nullptr);

signals:
    void trackSelected(int index);

private:
    void rebuild();
    void bindSlider(QSlider *slider, int index, int Track::*member, const QString &text);

    Project &m_project;
    QVBoxLayout *m_rows = nullptr;
    bool m_internalEdit = false;
};

}  // namespace lcms
