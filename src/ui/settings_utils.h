#pragma once

#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSettings>

namespace lcms {

// QSettings' INI backend percent-encodes spaces in section names (for example,
// "[Lynds Corp Music Studio]" becomes "[Lynds%20Corp%20Music%20Studio]").
// LyndsCorp's shared configuration file uses literal section names, so keep
// QSettings for its value/type handling and normalize section headers after
// every sync. Only section-header lines are normalized; all setting values,
// including those belonging to other applications, are left untouched.
inline bool syncLyndsSettings(QSettings &settings)
{
    settings.sync();
    if (settings.status() != QSettings::NoError)
        return false;

    const QString filePath = settings.fileName();
    QFile input(filePath);
    if (!input.open(QIODevice::ReadOnly))
        return false;

    const QByteArray original = input.readAll();
    if (input.error() != QFileDevice::NoError)
        return false;
    input.close();

    QByteArray normalized;
    normalized.reserve(original.size());

    qsizetype position = 0;
    while (position < original.size()) {
        const qsizetype newline = original.indexOf('\n', position);
        const qsizetype lineEnd = newline < 0 ? original.size() : newline;
        QByteArray line = original.mid(position, lineEnd - position);
        const bool hasCarriageReturn = line.endsWith('\r');
        if (hasCarriageReturn)
            line.chop(1);

        // Do not touch key/value lines. INI section headers occupy a complete
        // line and start with '[' and end with ']'.
        if (line.size() >= 2 && line.front() == '[' && line.back() == ']') {
            QByteArray sectionName = line.mid(1, line.size() - 2);
            sectionName.replace(QByteArrayLiteral("%20"), QByteArrayLiteral(" "));
            line = QByteArrayLiteral("[") + sectionName + QByteArrayLiteral("]");
        }
        if (hasCarriageReturn)
            line += '\r';

        normalized += line;
        if (newline >= 0)
            normalized += '\n';
        position = newline < 0 ? original.size() : newline + 1;
    }

    if (normalized == original)
        return true;

    const QFileDevice::Permissions permissions = QFileInfo(filePath).permissions();
    QSaveFile output(filePath);
    if (!output.open(QIODevice::WriteOnly))
        return false;
    output.setPermissions(permissions);
    if (output.write(normalized) != normalized.size()) {
        output.cancelWriting();
        return false;
    }
    return output.commit();
}

}  // namespace lcms
