/*
 * (C) 2026 see Authors.txt
 *
 * This file is part of MPC-HC.
 *
 * MPC-HC is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * MPC-HC is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#include "PoTranslator.h"

#include <QDir>
#include <QFile>
#include <QLocale>
#include <QSet>

namespace
{
    const QString kCatalogDir = QStringLiteral(":/po");

    // Decodes the C-style escapes of a quoted PO string.
    QString unescape(const QByteArray& quoted)
    {
        QByteArray out;
        out.reserve(quoted.size());
        for (qsizetype i = 0; i < quoted.size(); i++) {
            const char c = quoted[i];
            if (c == '\\' && i + 1 < quoted.size()) {
                const char next = quoted[++i];
                switch (next) {
                    case 'n':
                        out += '\n';
                        break;
                    case 't':
                        out += '\t';
                        break;
                    case 'r':
                        break;
                    default:
                        out += next;
                        break;
                }
            } else {
                out += c;
            }
        }
        return QString::fromUtf8(out);
    }

    QByteArray quotedPart(const QByteArray& line)
    {
        const qsizetype first = line.indexOf('"');
        const qsizetype last = line.lastIndexOf('"');
        return (first >= 0 && last > first) ? line.mid(first + 1, last - first - 1) : QByteArray();
    }
}

PoTranslator::PoTranslator(QObject* parent)
    : QTranslator(parent)
{
}

QStringList PoTranslator::availableLanguages()
{
    QSet<QString> codes;
    const QStringList files = QDir(kCatalogDir).entryList({ QStringLiteral("mpc-hc.*.menus.po") }, QDir::Files);
    for (const QString& file : files) {
        const QStringList parts = file.split(QLatin1Char('.'));
        if (parts.size() == 4) {
            codes.insert(parts[1]);
        }
    }
    QStringList result(codes.begin(), codes.end());
    result.sort();
    return result;
}

QString PoTranslator::languageName(const QString& code)
{
    const QLocale locale(code);
    if (locale.language() == QLocale::C) {
        return code;
    }
    QString name = locale.nativeLanguageName();
    if (name.isEmpty()) {
        name = QLocale::languageToString(locale.language());
    }
    if (!name.isEmpty()) {
        name[0] = name[0].toUpper();
    }
    if (code.contains(QLatin1Char('_'))) {
        name += QStringLiteral(" (%1)").arg(code.section(QLatin1Char('_'), 1));
    }
    return name;
}

QString PoTranslator::systemLanguage()
{
    const QStringList available = availableLanguages();
    const QString full = QLocale::system().name(); // e.g. "pt_BR"
    if (available.contains(full)) {
        return full;
    }
    const QString language = full.section(QLatin1Char('_'), 0, 0);
    if (available.contains(language)) {
        return language;
    }
    for (const QString& code : available) {
        if (code.startsWith(language + QLatin1Char('_'))) {
            return code;
        }
    }
    return QString();
}

bool PoTranslator::load(const QString& code)
{
    m_exact.clear();
    m_loose.clear();
    if (code.isEmpty() || code == QLatin1String("en")) {
        return false;
    }
    for (const char* kind : { "menus", "dialogs", "strings" }) {
        loadFile(QStringLiteral("%1/mpc-hc.%2.%3.po").arg(kCatalogDir, code, QString::fromLatin1(kind)));
    }
    // Strings that the Windows version does not have (if translated).
    loadFile(QStringLiteral(":/po-qt/mpc-hc-qt.%1.po").arg(code));
    return !m_exact.isEmpty();
}

void PoTranslator::loadFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    QByteArray id, text;
    enum { None, Id, Str } section = None;

    const auto flush = [&] {
        if (!id.isEmpty() && !text.isEmpty()) {
            const QString source = unescape(id);
            const QString translation = unescape(text);
            if (!m_exact.contains(source)) {
                m_exact.insert(source, translation);
            }
            const QString key = normalize(source);
            if (!key.isEmpty() && !m_loose.contains(key)) {
                m_loose.insert(key, translation);
            }
        }
        id.clear();
        text.clear();
    };

    while (!file.atEnd()) {
        const QByteArray line = file.readLine().trimmed();
        if (line.startsWith("msgid ")) {
            flush();
            section = Id;
            id = quotedPart(line);
        } else if (line.startsWith("msgstr ")) {
            section = Str;
            text = quotedPart(line);
        } else if (line.startsWith('"')) {
            if (section == Id) {
                id += quotedPart(line);
            } else if (section == Str) {
                text += quotedPart(line);
            }
        } else if (line.isEmpty() || line.startsWith("msgctxt")) {
            if (section == Str) {
                flush();
                section = None;
            }
        }
    }
    flush();
}

// Lower-case text without mnemonics, accelerator hints and trailing
// punctuation; the removed suffix is returned so it can be put back.
QString PoTranslator::normalize(const QString& text, QString* suffix)
{
    QString result = text;
    const qsizetype tab = result.indexOf(QLatin1Char('\t'));
    if (tab >= 0) {
        result.truncate(tab);
    }
    result.remove(QLatin1Char('&'));
    QString tail;
    for (;;) {
        if (result.endsWith(QLatin1String("..."))) {
            tail.prepend(QLatin1String("..."));
            result.chop(3);
        } else if (result.endsWith(QLatin1Char(':')) || result.endsWith(QLatin1Char(' '))) {
            tail.prepend(result.back());
            result.chop(1);
        } else {
            break;
        }
    }
    if (suffix) {
        *suffix = tail;
    }
    return result.toLower();
}

QString PoTranslator::translate(const char*, const char* sourceText, const char*, int) const
{
    if (!sourceText || !*sourceText) {
        return QString();
    }
    const QString source = QString::fromUtf8(sourceText);
    const auto exact = m_exact.constFind(source);
    if (exact != m_exact.constEnd()) {
        return exact.value();
    }
    QString suffix;
    const auto loose = m_loose.constFind(normalize(source, &suffix));
    if (loose == m_loose.constEnd()) {
        return QString();
    }
    // Reuse the translation without its own punctuation, then restore ours.
    QString translation = loose.value();
    const qsizetype tab = translation.indexOf(QLatin1Char('\t'));
    if (tab >= 0) {
        translation.truncate(tab);
    }
    while (translation.endsWith(QLatin1String("...")) || translation.endsWith(QLatin1Char(':'))
            || translation.endsWith(QLatin1Char(' '))) {
        translation.chop(translation.endsWith(QLatin1String("...")) ? 3 : 1);
    }
    if (!source.contains(QLatin1Char('&'))) {
        translation.remove(QLatin1Char('&'));
    }
    return translation + suffix;
}
