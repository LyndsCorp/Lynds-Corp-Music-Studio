#include "ui/mixer_view.h"

#include <QCheckBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

namespace lcms {

namespace {

QSlider *makeSlider(int value, const QString &tooltip)
{
    auto *s = new QSlider(Qt::Horizontal);
    s->setRange(0, 127);
    s->setValue(value);
    s->setToolTip(tooltip);
    s->setMinimumWidth(120);
    return s;
}

}  // namespace

MixerView::MixerView(Project &project, QWidget *parent)
    : QScrollArea(parent), m_project(project)
{
    setWidgetResizable(true);
    setFrameShape(QFrame::NoFrame);
    auto *content = new QWidget(this);
    m_rows = new QVBoxLayout(content);
    m_rows->setSpacing(8);
    setWidget(content);

    connect(&m_project, &Project::songChanged, this, [this] {
        if (!m_internalEdit)
            rebuild();
    });
    rebuild();
}

void MixerView::bindSlider(QSlider *slider, int index, int Track::*member, const QString &text)
{
    connect(slider, &QSlider::sliderPressed, this, [this] { m_project.beginDrag(); });
    connect(slider, &QSlider::sliderReleased, this, [this, text] {
        m_internalEdit = true;
        m_project.commitDrag(text);
        m_internalEdit = false;
    });
    connect(slider, &QSlider::valueChanged, this, [this, slider, index, member, text](int value) {
        const auto &tracks = m_project.song().tracks;
        if (index < 0 || index >= static_cast<int>(tracks.size()) || tracks[static_cast<std::size_t>(index)].*member == value)
            return;
        m_internalEdit = true;
        if (slider->isSliderDown()) {
            m_project.updateDrag([index, member, value](Song &s) {
                s.tracks[static_cast<std::size_t>(index)].*member = value;
            });
        } else {
            setTrackField(m_project, index, member, value, text);
        }
        m_internalEdit = false;
    });
}

void MixerView::rebuild()
{
    while (QLayoutItem *item = m_rows->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }

    const Song &song = m_project.song();
    for (int i = 0; i < static_cast<int>(song.tracks.size()); ++i) {
        const Track &t = song.tracks[static_cast<std::size_t>(i)];
        auto *row = new QFrame;
        row->setObjectName(QStringLiteral("panel"));
        auto *lay = new QHBoxLayout(row);
        lay->setContentsMargins(12, 8, 12, 8);

        auto *name = new QPushButton(QStringLiteral("%1 · %2").arg(t.name).arg(i + 1));
        name->setFlat(true);
        name->setMinimumWidth(150);
        name->setStyleSheet(QStringLiteral("text-align:left; font-weight:700; color:%1;").arg(t.color.name()));
        connect(name, &QPushButton::clicked, this, [this, i] { emit trackSelected(i); });
        lay->addWidget(name);
        lay->addWidget(new QLabel(QStringLiteral("B%1 / P%2").arg(t.bank).arg(t.preset)));

        lay->addWidget(new QLabel(QStringLiteral("")));
        auto *volume = makeSlider(t.volume, QStringLiteral("Volumen"));
        bindSlider(volume, i, &Track::volume, QStringLiteral("Volumen de pista"));
        lay->addWidget(volume, 1);

        lay->addWidget(new QLabel(QStringLiteral("")));
        auto *pan = makeSlider(t.pan, QStringLiteral("Panorama"));
        pan->setMaximumWidth(105);
        bindSlider(pan, i, &Track::pan, QStringLiteral("Panorama de pista"));
        lay->addWidget(pan);

        lay->addWidget(new QLabel(QStringLiteral("")));
        auto *reverb = makeSlider(t.reverbSend, QStringLiteral("Envío de reverb"));
        reverb->setMaximumWidth(90);
        bindSlider(reverb, i, &Track::reverbSend, QStringLiteral("Envío de reverb"));
        lay->addWidget(reverb);

        auto *mute = new QCheckBox(QStringLiteral("Silenciar"));
        mute->setChecked(t.muted);
        connect(mute, &QCheckBox::toggled, this, [this, i](bool checked) {
            m_internalEdit = true;
            setTrackField(m_project, i, &Track::muted, checked,
                          checked ? QStringLiteral("Silenciar pista") : QStringLiteral("Activar pista"));
            m_internalEdit = false;
        });
        lay->addWidget(mute);

        auto *solo = new QCheckBox(QStringLiteral("Solo"));
        solo->setChecked(t.solo);
        connect(solo, &QCheckBox::toggled, this, [this, i](bool checked) {
            m_internalEdit = true;
            setTrackField(m_project, i, &Track::solo, checked, QStringLiteral("Solo"));
            m_internalEdit = false;
        });
        lay->addWidget(solo);

        m_rows->addWidget(row);
    }
    m_rows->addStretch();
}

}  // namespace lcms
