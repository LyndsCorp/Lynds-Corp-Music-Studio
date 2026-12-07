#pragma once

#include <QString>

namespace lcms {

inline QString studioStyleSheet()
{
    return QStringLiteral(R"(
        QWidget { background: #111722; color: #e8edf5; font-family: "Noto Sans", "DejaVu Sans", sans-serif; font-size: 10pt; }
        QLabel#mutedLabel { color: #8694aa; }
        QLabel#sectionTitle { color: #dce6f6; font-size: 11pt; font-weight: 700; }
        QLabel#tipLabel { background: #202b3d; color: #c4d2e7; border: 1px solid #33425a; border-radius: 12px; padding: 11px; }
        QFrame#panel { background: #192333; border: 1px solid #2e4059; border-radius: 12px; }
        QPushButton { background: #283447; color: #edf3fb; border: 1px solid #394a63; border-radius: 9px; padding: 6px 10px; font-weight: 600; }
        QPushButton:hover { border: 1px solid #8db4ff; background: #33445d; }
        QPushButton:pressed { background: #1b2637; }
        QPushButton:disabled { color: #5d6b80; background: #1b2432; }
        QPushButton[kind="primary"] { background: #315d9e; border-color: #4678c2; }
        QPushButton[kind="success"] { background: #246c58; border-color: #358c72; }
        QPushButton[kind="danger"] { background: #653846; border-color: #865064; }
        QListWidget, QComboBox, QSpinBox, QLineEdit { background: #1b2432; border: 1px solid #35445a; border-radius: 8px; padding: 6px; selection-background-color: #315d9e; }
        QListWidget::item { padding: 7px; border-radius: 6px; }
        QListWidget::item:selected { background: #2c4770; }
        QScrollArea { background: #171d29; border: 1px solid #2e3b50; border-radius: 10px; }
        QScrollBar:vertical { background: #192231; width: 13px; margin: 2px; }
        QScrollBar::handle:vertical { background: #465773; border-radius: 6px; min-height: 28px; }
        QScrollBar:horizontal { background: #192231; height: 13px; margin: 2px; }
        QScrollBar::handle:horizontal { background: #465773; border-radius: 6px; min-width: 28px; }
        QSplitter::handle { background: #273448; width: 3px; }
        QTabWidget::pane { border: 1px solid #2e3b50; border-radius: 9px; }
        QTabBar::tab { background: #1b2432; border: 1px solid #35445a; padding: 8px 15px; margin-right: 4px; border-top-left-radius: 8px; border-top-right-radius: 8px; }
        QTabBar::tab:selected { background: #2b3c55; border-color: #6386b8; }
        QCheckBox { spacing: 7px; }
        QSlider::groove:horizontal { border: none; height: 5px; background: #29374b; border-radius: 2px; }
        QSlider::handle:horizontal { background: #8db4ff; border: 1px solid #a9c8f6; width: 13px; margin: -5px 0; border-radius: 6px; }
    )");
}

}  // namespace lcms
