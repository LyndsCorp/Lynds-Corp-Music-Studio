#include "ui/dialogs.h"

#include "audio/audio_engine.h"
#include "ui/settings_utils.h"

#include <algorithm>

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFrame>
#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QInputDialog>
#include <QSettings>
#include <QStringList>
#include <QVariantMap>
#include <QLocale>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

namespace lcms {

namespace {

QSlider *addSlider(QFormLayout *form, const QString &label, int lo, int hi, int value,
                    double displayScale = 1.0)
{
    auto *slider = new QSlider(Qt::Horizontal);
    slider->setRange(lo, hi);
    slider->setValue(value);
    auto *number = new QLabel;
    number->setMinimumWidth(42);
    auto updateNumber = [number, displayScale](int v) {
        number->setText(displayScale == 1.0
            ? QString::number(v)
            : QString::number(static_cast<double>(v) / displayScale, 'f', 2));
    };
    updateNumber(value);
    auto *row = new QHBoxLayout;
    row->addWidget(slider, 1);
    row->addWidget(number);
    form->addRow(label, row);
    QObject::connect(slider, &QSlider::valueChanged, number, updateNumber);
    return slider;
}

}  // namespace

bool choosePreset(QWidget *parent, AudioEngine &audio, const std::vector<PresetInfo> &presets,
                  QSettings &settings, int &bank, int &preset)
{
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("Explorador de instrumentos"));
    dlg.resize(780, 660);
    auto *layout = new QVBoxLayout(&dlg);

    auto *filterRow = new QHBoxLayout;
    auto *search = new QLineEdit;
    search->setPlaceholderText(QStringLiteral("Buscar por instrumento, banco, programa o etiqueta…"));
    auto *favoritesOnly = new QCheckBox(QStringLiteral("Solo favoritos"));
    filterRow->addWidget(search, 1);
    filterRow->addWidget(favoritesOnly);
    layout->addLayout(filterRow);

    auto *list = new QListWidget;
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(list, 1);

    auto *selectedLabel = new QLabel(QStringLiteral("Selecciona un instrumento para escucharlo."));
    selectedLabel->setObjectName(QStringLiteral("sectionTitle"));
    layout->addWidget(selectedLabel);

    auto *catalogActions = new QHBoxLayout;
    auto *favoriteButton = new QPushButton(QStringLiteral("☆ Añadir a favoritos"));
    auto *tagsButton = new QPushButton(QStringLiteral("Editar etiquetas…"));
    catalogActions->addWidget(favoriteButton);
    catalogActions->addWidget(tagsButton);
    catalogActions->addStretch();
    layout->addLayout(catalogActions);

    auto *keys = new QHBoxLayout;
    const int pitches[] = {60, 62, 64, 65, 67, 69, 71, 72};
    const char *names[] = {"Do", "Re", "Mi", "Fa", "Sol", "La", "Si", "Do+"};
    for (int i = 0; i < 8; ++i) {
        auto *key = new QPushButton(QString::fromUtf8(names[i]));
        key->setMinimumHeight(52);
        keys->addWidget(key);
        const int pitch = pitches[i];
        QObject::connect(key, &QPushButton::pressed, &dlg, [&audio, pitch] { audio.noteOn(kPreviewChannel, pitch, 100); });
        QObject::connect(key, &QPushButton::released, &dlg, [&audio, pitch] { audio.noteOff(kPreviewChannel, pitch); });
    }
    layout->addLayout(keys);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);

    QStringList favoriteIds = settings.value(QStringLiteral("favoriteInstruments")).toStringList();
    QVariantMap tagMap = settings.value(QStringLiteral("instrumentTags")).toMap();
    const auto presetId = [](const PresetInfo &p) {
        return QStringLiteral("%1:%2").arg(p.bank).arg(p.preset);
    };
    auto selectedIndex = [&]() -> int {
        if (!list->currentItem())
            return -1;
        return list->currentItem()->data(Qt::UserRole).toInt();
    };
    auto updateCatalogButtons = [&] {
        const int index = selectedIndex();
        if (index < 0 || index >= static_cast<int>(presets.size())) {
            favoriteButton->setEnabled(false);
            tagsButton->setEnabled(false);
            favoriteButton->setText(QStringLiteral("☆ Añadir a favoritos"));
            return;
        }
        const QString id = presetId(presets[static_cast<std::size_t>(index)]);
        const bool favorite = favoriteIds.contains(id);
        favoriteButton->setEnabled(true);
        tagsButton->setEnabled(true);
        favoriteButton->setText(favorite ? QStringLiteral("★ Quitar de favoritos")
                                         : QStringLiteral("☆ Añadir a favoritos"));
    };

    auto refill = [&] {
        const int previous = selectedIndex();
        list->clear();
        const QString needle = search->text().trimmed().toCaseFolded();
        for (std::size_t i = 0; i < presets.size(); ++i) {
            const PresetInfo &p = presets[i];
            const QString id = presetId(p);
            const QStringList tags = tagMap.value(id).toStringList();
            const bool favorite = favoriteIds.contains(id);
            if (favoritesOnly->isChecked() && !favorite)
                continue;

            const QString tagText = tags.join(QStringLiteral(", "));
            const QString searchText = QStringLiteral("%1 %2 %3 %4")
                                           .arg(p.name).arg(p.bank).arg(p.preset).arg(tagText).toCaseFolded();
            if (!needle.isEmpty() && !searchText.contains(needle))
                continue;

            QString label = favorite ? QStringLiteral("★ ") : QString();
            label += QStringLiteral("%1   ·   Banco %2   ·   Programa %3").arg(p.name).arg(p.bank).arg(p.preset);
            if (!tagText.isEmpty())
                label += QStringLiteral("   ·   [%1]").arg(tagText);
            auto *item = new QListWidgetItem(label, list);
            item->setData(Qt::UserRole, static_cast<int>(i));
            if (static_cast<int>(i) == previous)
                list->setCurrentItem(item);
        }
        if (!list->currentItem() && list->count() > 0)
            list->setCurrentRow(0);
        updateCatalogButtons();
    };

    QObject::connect(search, &QLineEdit::textChanged, &dlg, [&](const QString &) { refill(); });
    QObject::connect(favoritesOnly, &QCheckBox::toggled, &dlg, [&](bool) { refill(); });
    QObject::connect(list, &QListWidget::currentRowChanged, &dlg, [&](int row) {
        if (row < 0 || !list->currentItem()) {
            selectedLabel->setText(QStringLiteral("Selecciona un instrumento para escucharlo."));
            updateCatalogButtons();
            return;
        }
        const int index = selectedIndex();
        if (index < 0 || index >= static_cast<int>(presets.size()))
            return;
        const PresetInfo &p = presets[static_cast<std::size_t>(index)];
        selectedLabel->setText(QStringLiteral("%1 · Banco %2 · Programa %3")
                                   .arg(p.name).arg(p.bank).arg(p.preset));
        audio.selectProgram(kPreviewChannel, p.bank, p.preset);
        audio.allSoundsOff(kPreviewChannel);
        updateCatalogButtons();
    });

    QObject::connect(favoriteButton, &QPushButton::clicked, &dlg, [&] {
        const int index = selectedIndex();
        if (index < 0 || index >= static_cast<int>(presets.size()))
            return;
        const QString id = presetId(presets[static_cast<std::size_t>(index)]);
        if (favoriteIds.contains(id))
            favoriteIds.removeAll(id);
        else
            favoriteIds.append(id);
        settings.setValue(QStringLiteral("favoriteInstruments"), favoriteIds);
        syncLyndsSettings(settings);
        refill();
    });

    QObject::connect(tagsButton, &QPushButton::clicked, &dlg, [&] {
        const int index = selectedIndex();
        if (index < 0 || index >= static_cast<int>(presets.size()))
            return;
        const PresetInfo &p = presets[static_cast<std::size_t>(index)];
        const QString id = presetId(p);
        const QString current = tagMap.value(id).toStringList().join(QStringLiteral(", "));
        bool ok = false;
        const QString value = QInputDialog::getText(
            &dlg, QStringLiteral("Etiquetas del instrumento"),
            QStringLiteral("Etiquetas separadas por comas (por ejemplo: cálido, bajo, cine):"),
            QLineEdit::Normal, current, &ok);
        if (!ok)
            return;
        QStringList tags;
        for (const QString &part : value.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString tag = part.trimmed();
            if (!tag.isEmpty() && !tags.contains(tag, Qt::CaseInsensitive))
                tags.append(tag);
        }
        if (tags.isEmpty())
            tagMap.remove(id);
        else
            tagMap.insert(id, tags);
        settings.setValue(QStringLiteral("instrumentTags"), QVariant::fromValue(tagMap));
        syncLyndsSettings(settings);
        refill();
    });

    QObject::connect(list, &QListWidget::itemDoubleClicked, &dlg, [&dlg] { dlg.accept(); });
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    refill();
    const bool accepted = dlg.exec() == QDialog::Accepted;
    audio.allSoundsOff(kPreviewChannel);
    if (!accepted || selectedIndex() < 0)
        return false;
    const PresetInfo &chosen = presets[static_cast<std::size_t>(selectedIndex())];
    bank = chosen.bank;
    preset = chosen.preset;
    return true;
}

void editEffects(QWidget *parent, const Effects &initial, const std::function<void(const Effects &)> &onChange)
{
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("Efectos globales"));
    dlg.setMinimumWidth(520);
    auto *layout = new QVBoxLayout(&dlg);
    Effects fx = initial;

    auto *reverbBox = new QFrame;
    reverbBox->setObjectName(QStringLiteral("panel"));
    auto *reverbLayout = new QVBoxLayout(reverbBox);
    auto *reverbOn = new QCheckBox(QStringLiteral("Reverb"));
    reverbOn->setChecked(fx.reverbEnabled);
    reverbLayout->addWidget(reverbOn);
    auto *reverbForm = new QFormLayout;
    reverbLayout->addLayout(reverbForm);
    auto *room = addSlider(reverbForm, QStringLiteral("Tamaño de sala"), 0, 100, static_cast<int>(fx.reverbRoom * 100));
    auto *damp = addSlider(reverbForm, QStringLiteral("Absorción"), 0, 100, static_cast<int>(fx.reverbDamping * 100));
    auto *width = addSlider(reverbForm, QStringLiteral("Anchura estéreo"), 0, 100, static_cast<int>(fx.reverbWidth));
    auto *rlevel = addSlider(reverbForm, QStringLiteral("Cantidad"), 0, 100, static_cast<int>(fx.reverbLevel * 100));
    layout->addWidget(reverbBox);

    auto *chorusBox = new QFrame;
    chorusBox->setObjectName(QStringLiteral("panel"));
    auto *chorusLayout = new QVBoxLayout(chorusBox);
    auto *chorusOn = new QCheckBox(QStringLiteral("Chorus"));
    chorusOn->setChecked(fx.chorusEnabled);
    chorusLayout->addWidget(chorusOn);
    auto *chorusForm = new QFormLayout;
    chorusLayout->addLayout(chorusForm);
    auto *voices = addSlider(chorusForm, QStringLiteral("Voces"), 0, 8, fx.chorusVoices);
    auto *clevel = addSlider(chorusForm, QStringLiteral("Cantidad"), 0, 1000,
                             static_cast<int>(fx.chorusLevel * 100), 100.0);
    auto *speed = addSlider(chorusForm, QStringLiteral("Velocidad"), 10, 500, static_cast<int>(fx.chorusSpeed * 100));
    auto *depth = addSlider(chorusForm, QStringLiteral("Profundidad"), 0, 210, static_cast<int>(fx.chorusDepth * 10));
    layout->addWidget(chorusBox);

    auto apply = [&] {
        fx.reverbEnabled = reverbOn->isChecked();
        fx.reverbRoom = room->value() / 100.0;
        fx.reverbDamping = damp->value() / 100.0;
        fx.reverbWidth = width->value();
        fx.reverbLevel = rlevel->value() / 100.0;
        fx.chorusEnabled = chorusOn->isChecked();
        fx.chorusVoices = voices->value();
        fx.chorusLevel = clevel->value() / 100.0;
        fx.chorusSpeed = speed->value() / 100.0;
        fx.chorusDepth = depth->value() / 10.0;
        onChange(fx);
    };
    QObject::connect(reverbOn, &QCheckBox::toggled, &dlg, [apply](bool) { apply(); });
    QObject::connect(chorusOn, &QCheckBox::toggled, &dlg, [apply](bool) { apply(); });
    for (QSlider *s : {room, damp, width, rlevel, voices, clevel, speed, depth})
        QObject::connect(s, &QSlider::valueChanged, &dlg, [apply](int) { apply(); });

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    layout->addWidget(buttons);
    dlg.exec();
}

bool chooseExportOptions(QWidget *parent, ExportOptions &opts, ExportMetadata &metadata, double songSeconds)
{
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("Opciones de exportación de audio"));
    auto *form = new QFormLayout;

    auto *format = new QComboBox;
    for (AudioFormat f : {AudioFormat::Wav, AudioFormat::Mp3, AudioFormat::Flac,
                          AudioFormat::Aiff, AudioFormat::Au, AudioFormat::Raw})
        format->addItem(formatName(f), static_cast<int>(f));
    format->setCurrentIndex(std::max(0, format->findData(static_cast<int>(opts.format))));
    form->addRow(QStringLiteral("Formato:"), format);

    auto *depth = new QComboBox;
    form->addRow(QStringLiteral("Profundidad:"), depth);

    auto *rate = new QComboBox;
    for (int r : {8000, 16000, 22050, 32000, 44100, 48000})
        rate->addItem(QStringLiteral("%1 Hz").arg(r), r);
    rate->setCurrentIndex(std::max(0, rate->findData(opts.sampleRate)));
    form->addRow(QStringLiteral("Frecuencia:"), rate);

    auto *channels = new QComboBox;
    channels->addItem(QStringLiteral("Estéreo"), 2);
    channels->addItem(QStringLiteral("Mono"), 1);
    channels->setCurrentIndex(opts.channels == 1 ? 1 : 0);
    form->addRow(QStringLiteral("Canales:"), channels);

    auto *bitrate = new QComboBox;
    for (int value : {128, 192, 256, 320})
        bitrate->addItem(QStringLiteral("%1 kb/s").arg(value), value);
    bitrate->setCurrentIndex(std::max(0, bitrate->findData(opts.mp3Bitrate)));
    form->addRow(QStringLiteral("Calidad MP3:"), bitrate);

    auto *tail = new QDoubleSpinBox;
    tail->setRange(0.0, 10.0);
    tail->setSingleStep(0.5);
    tail->setSuffix(QStringLiteral(" s"));
    tail->setValue(opts.tailSeconds);
    form->addRow(QStringLiteral("Cola de reverb:"), tail);

    auto *metadataBox = new QGroupBox(QStringLiteral("Metadatos y portada (MP3)"));
    auto *metadataForm = new QFormLayout(metadataBox);
    auto *title = new QLineEdit(metadata.title);
    auto *artist = new QLineEdit(metadata.artist);
    auto *album = new QLineEdit(metadata.album);
    auto *year = new QLineEdit(metadata.year);
    year->setMaxLength(4);
    auto *genre = new QLineEdit(metadata.genre);
    auto *comment = new QLineEdit(metadata.comment);
    metadataForm->addRow(QStringLiteral("Título:"), title);
    metadataForm->addRow(QStringLiteral("Artista:"), artist);
    metadataForm->addRow(QStringLiteral("Álbum:"), album);
    metadataForm->addRow(QStringLiteral("Año:"), year);
    metadataForm->addRow(QStringLiteral("Género:"), genre);
    metadataForm->addRow(QStringLiteral("Comentario:"), comment);
    auto *coverRow = new QHBoxLayout;
    auto *coverPath = new QLineEdit(metadata.coverPath);
    coverPath->setReadOnly(true);
    coverPath->setPlaceholderText(QStringLiteral("Sin portada seleccionada"));
    auto *coverButton = new QPushButton(QStringLiteral("Elegir imagen…"));
    coverRow->addWidget(coverPath, 1);
    coverRow->addWidget(coverButton);
    metadataForm->addRow(QStringLiteral("Portada:"), coverRow);
    QObject::connect(coverButton, &QPushButton::clicked, &dlg, [&] {
        const QString path = QFileDialog::getOpenFileName(
            &dlg, QStringLiteral("Elegir portada"), QString(),
            QStringLiteral("Imágenes (*.png *.jpg *.jpeg *.webp *.bmp)"));
        if (!path.isEmpty())
            coverPath->setText(path);
    });

    auto *estimate = new QLabel;
    estimate->setWordWrap(true);
    form->addRow(QStringLiteral("Tamaño aproximado:"), estimate);

    auto currentFormat = [format] { return static_cast<AudioFormat>(format->currentData().toInt()); };
    auto currentDepth = [depth] { return static_cast<SampleDepth>(depth->currentData().toInt()); };
    auto refillDepths = [&] {
        const SampleDepth keep = depth->count() ? currentDepth() : opts.depth;
        depth->blockSignals(true);
        depth->clear();
        const AudioFormat f = currentFormat();
        for (SampleDepth d : {SampleDepth::Pcm16, SampleDepth::Pcm24, SampleDepth::Float32}) {
            if (!depthSupported(f, d))
                continue;
            const QString label = d == SampleDepth::Pcm16 ? QStringLiteral("16 bits")
                : d == SampleDepth::Pcm24 ? QStringLiteral("24 bits") : QStringLiteral("32 bits (float)");
            depth->addItem(label, static_cast<int>(d));
        }
        const int idx = depth->findData(static_cast<int>(keep));
        depth->setCurrentIndex(idx >= 0 ? idx : 0);
        depth->blockSignals(false);
    };
    auto updateEstimate = [&] {
        const double frames = (songSeconds + tail->value()) * rate->currentData().toInt();
        const int ch = channels->currentData().toInt();
        const double bytesPerSample = currentDepth() == SampleDepth::Pcm16 ? 2.0
            : currentDepth() == SampleDepth::Pcm24 ? 3.0 : 4.0;
        double bytes = frames * ch * bytesPerSample;
        QString note;
        if (currentFormat() == AudioFormat::Flac) {
            bytes *= 0.6;
            note = QStringLiteral(" (FLAC: estimación, depende del contenido)");
        } else if (currentFormat() == AudioFormat::Mp3) {
            bytes = (songSeconds + tail->value()) * bitrate->currentData().toInt() * 1000.0 / 8.0;
            note = QStringLiteral(" (MP3: aproximado)");
        }
        const double mb = bytes / (1024.0 * 1024.0);
        estimate->setText(QStringLiteral("%1 MB%2").arg(QLocale().toString(mb, 'f', 2)).arg(note));
    };

    QObject::connect(depth, &QComboBox::currentIndexChanged, &dlg, [&] { updateEstimate(); });
    QObject::connect(rate, &QComboBox::currentIndexChanged, &dlg, [&] { updateEstimate(); });
    QObject::connect(channels, &QComboBox::currentIndexChanged, &dlg, [&] { updateEstimate(); });
    QObject::connect(bitrate, &QComboBox::currentIndexChanged, &dlg, [&] { updateEstimate(); });
    QObject::connect(tail, &QDoubleSpinBox::valueChanged, &dlg, [&] { updateEstimate(); });
    auto updateFormatFields = [&] {
        const bool mp3 = currentFormat() == AudioFormat::Mp3;
        bitrate->setVisible(mp3);
        metadataBox->setVisible(mp3);
        updateEstimate();
    };
    QObject::connect(format, &QComboBox::currentIndexChanged, &dlg, [&] {
        refillDepths();
        updateFormatFields();
    });

    // Initial depth list uses the stored option; then fill the estimate.
    refillDepths();
    const int wanted = static_cast<int>(opts.depth);
    if (const int idx = depth->findData(wanted); idx >= 0)
        depth->setCurrentIndex(idx);
    updateFormatFields();

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    auto *layout = new QVBoxLayout(&dlg);
    layout->addLayout(form);
    layout->addWidget(metadataBox);
    layout->addWidget(buttons);

    if (dlg.exec() != QDialog::Accepted)
        return false;

    opts.format = currentFormat();
    opts.depth = currentDepth();
    opts.sampleRate = rate->currentData().toInt();
    opts.channels = channels->currentData().toInt();
    opts.tailSeconds = tail->value();
    opts.mp3Bitrate = bitrate->currentData().toInt();
    metadata.title = title->text().trimmed();
    metadata.artist = artist->text().trimmed();
    metadata.album = album->text().trimmed();
    metadata.year = year->text().trimmed();
    metadata.genre = genre->text().trimmed();
    metadata.comment = comment->text().trimmed();
    metadata.coverPath = coverPath->text();
    return true;
}

}  // namespace lcms
