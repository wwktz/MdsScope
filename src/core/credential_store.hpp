// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QString>

enum class CredentialStoreReadResult {
    Found,
    NotFound,
    Unavailable,
    Error,
    AccessDenied,
};

#ifdef Q_OS_MACOS
bool macKeychainNeedsUserAction();
bool useMacCredentialForCurrentSession(const QByteArray& payload);
void beginMacKeychainSession();
bool authorizeMacKeychainAccess(QString* error);
#endif

QString credentialStoreName();
CredentialStoreReadResult readNativeCredential(
    QByteArray* payload,
    QString* error = nullptr);
bool writeNativeCredential(
    const QByteArray& payload,
    QString* error = nullptr);
bool removeNativeCredential(QString* error = nullptr);
