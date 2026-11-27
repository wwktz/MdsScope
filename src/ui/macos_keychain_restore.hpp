// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "core/credential_store.hpp"

#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace MacKeychainRestore {
constexpr int Restored = 100;

inline void addToDialog(QDialog* dialog, QVBoxLayout* layout, const QString& message,
                        bool (*authorize)(QString*) = authorizeMacKeychainAccess)
{
    auto* label = new QLabel(message, dialog);
    label->setWordWrap(true);
    auto* restore = new QPushButton(QStringLiteral("Use Saved Credentials…"), dialog);
    restore->setAutoDefault(false);
    layout->addWidget(label);
    layout->addWidget(restore, 0, Qt::AlignLeft);
    QObject::connect(restore, &QPushButton::clicked, dialog, [dialog, label, message, authorize] {
        QString error;
        if (authorize(&error)) {
            dialog->done(Restored);
        } else {
            label->setText(message + QLatin1Char(' ') + error);
        }
    });
}
}
