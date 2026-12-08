/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QObject>

class KModifierKeyInfo;

/**
 * Caps Lock and Num Lock, as the compositor reports them. Under Wayland only
 * KWin knows, and it tells KModifierKeyInfo through its keystate protocol;
 * without KGuiAddons at build time this stays silent.
 */
class LockKeys : public QObject
{
    Q_OBJECT

public:
    explicit LockKeys(QObject *parent = nullptr);

Q_SIGNALS:
    void capsLockChanged(bool on);
    void numLockChanged(bool on);

private:
    KModifierKeyInfo *m_info = nullptr;
};
