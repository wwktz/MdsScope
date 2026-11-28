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
bool macApiNeedsUserAction();
bool authorizeMacApiAccess(QString* error);
CredentialStoreReadResult readMacApiCredential(QByteArray* payload);
bool saveMacApiCredential(const QByteArray& payload, bool interactive, QString* error);
void useMacApiSession(const QByteArray& payload, bool temporary);
bool signOutTemporaryMacLogin();
bool useMacCredentialForCurrentSession(const QByteArray& payload);
void beginMacKeychainSession();
bool authorizeMacKeychainAccess(QString* error);
QString createMacSshSecret(const QByteArray& value, bool testing, QString* error);
bool readMacSshSecret(const QString& id, bool testing, QByteArray* data, bool authorize = false,
                      QString* error = nullptr);
void removeMacSshSecret(const QString& id, bool testing);
#endif

QString credentialStoreName();
CredentialStoreReadResult readNativeCredential(
    QByteArray* payload,
    QString* error = nullptr);
bool writeNativeCredential(
    const QByteArray& payload,
    QString* error = nullptr);
bool removeNativeCredential(QString* error = nullptr);
