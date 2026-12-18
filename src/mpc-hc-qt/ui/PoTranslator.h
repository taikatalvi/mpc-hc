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

#pragma once

#include <QHash>
#include <QString>
#include <QStringList>
#include <QTranslator>

// Translator fed by the gettext catalogs of the Windows version
// (src/mpc-hc/mpcresources/PO), which are embedded as resources. Lookup is by
// source text; mnemonics and trailing punctuation are matched loosely so that
// "Open File..." finds the translation of "&Open File...".
class PoTranslator : public QTranslator
{
    Q_OBJECT

public:
    explicit PoTranslator(QObject* parent = nullptr);

    // Language codes for which catalogs are available ("ru", "pt_BR", ...).
    static QStringList availableLanguages();
    // Native name of a language code for display.
    static QString languageName(const QString& code);
    // Catalog code matching the system locale, empty if there is none.
    static QString systemLanguage();

    bool load(const QString& code);

    QString translate(const char* context, const char* sourceText,
                      const char* disambiguation = nullptr, int n = -1) const override;
    bool isEmpty() const override { return m_exact.isEmpty(); }

private:
    void loadFile(const QString& path);
    static QString normalize(const QString& text, QString* suffix = nullptr);

    QHash<QString, QString> m_exact;
    QHash<QString, QString> m_loose;
};
