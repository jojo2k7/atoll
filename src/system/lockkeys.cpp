/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "lockkeys.h"

#ifdef ATOLL_HAVE_GUIADDONS
#include <KModifierKeyInfo>
#endif

LockKeys::LockKeys(QObject *parent)
    : QObject(parent)
{
#ifdef ATOLL_HAVE_GUIADDONS
    m_info = new KModifierKeyInfo(this);
    connect(m_info, &KModifierKeyInfo::keyLocked, this, [this](Qt::Key key, bool on) {
        if (key == Qt::Key_CapsLock) {
            Q_EMIT capsLockChanged(on);
        } else if (key == Qt::Key_NumLock) {
            Q_EMIT numLockChanged(on);
        }
    });
#endif
}
