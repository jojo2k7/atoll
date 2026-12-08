/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QObject>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

/**
 * The last few things copied, from Plasma's own clipboard history.
 *
 * Plasma 6 keeps that history in a small SQLite database and no longer offers
 * it over D-Bus, so it is read from there - read-only, only when the island is
 * asked to show it, and never while the screen is locked. Choosing an entry
 * puts it back on the clipboard, where Plasma moves it to the top as usual.
 */
class ClipboardHistory : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Accessed through App.clipboard")

    Q_PROPERTY(bool available READ available CONSTANT)

public:
    explicit ClipboardHistory(QObject *parent = nullptr);
    ~ClipboardHistory() override;

    bool available() const;

    /** Newest first: [{text, starred}], text entries only. */
    Q_INVOKABLE QVariantList recent(int limit = 8) const;
    Q_INVOKABLE void copy(const QString &text);

private:
    QString m_path;
};
