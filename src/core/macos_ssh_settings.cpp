// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#include "api_auth.hpp"
#include "app_paths.hpp"
#include "credential_store.hpp"
#include "internal/auth_payload.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QMutex>
#include <QSettings>
#include <QVariantMap>

namespace {
QString connectionKey()
{
    const auto profile = qEnvironmentVariable("MDSSCOPE_CREDENTIAL_PROFILE").trimmed();
    return QStringLiteral("ssh/connection-") +
           QString::fromLatin1((profile.isEmpty() ? QByteArrayLiteral("default") : profile.toUtf8()).toHex());
}

QVariantMap connectionFields(const SshSettings& settings)
{
    return {{"mode", static_cast<int>(settings.mode)}, {"host", settings.host}, {"port", settings.port},
            {"user", settings.user}, {"identityFile", settings.identityFile}};
}

bool sameDestination(const SshSettings& a, const SshSettings& b)
{
    return a.host == b.host && a.port == b.port && a.user == b.user;
}

// Keep a one-time Keychain grant valid for this process. The UUID changes when
// a password is replaced, including when another MdsScope process replaces it.
QMutex passwordMutex;
QString cachedId;
QByteArray cachedSecret;
bool loadPassword(const QString& id, CachedAuth* auth, bool authorize = false, QString* error = nullptr)
{
    QMutexLocker lock(&passwordMutex);
    if (cachedId != id || authorize) {
        cachedId = id;
        cachedSecret.clear();
        readMacSshSecret(id, false, &cachedSecret, authorize, error);
    }
    return deserializeAuthPayload(cachedSecret, auth);
}

QString editLockPath(const QSettings& prefs)
{
    return prefs.fileName() + QStringLiteral(".ssh-edit.lock");
}
}

SshSettings loadSshSettings(bool* needsAuthorization)
{
    if (needsAuthorization) {
        *needsAuthorization = false;
    }
    QSettings prefs(uiSettingsPath({}), QSettings::IniFormat);
    const QString key = connectionKey();
    const auto fields = prefs.value(key).toMap();
    if (fields.isEmpty()) {
        CachedAuth auth;
        loadCachedAuth(&auth);
        if (needsAuthorization) {
            *needsAuthorization = macKeychainNeedsUserAction();
        }
        // Once the old combined record can be read, retain its public fields
        // across builds. The password stays in the original Keychain item.
        if (!auth.ssh.host.isEmpty()) {
            QLockFile lock(editLockPath(prefs));
            if (lock.tryLock()) {
                prefs.sync();
                if (!prefs.contains(key)) {
                    auto legacy = connectionFields(auth.ssh);
                    legacy.insert("legacyPassword", !auth.ssh.password.isEmpty());
                    prefs.setValue(key, legacy);
                    prefs.sync();
                }
            }
        }
        return auth.ssh;
    }

    SshSettings result;
    result.mode = static_cast<SshMode>(fields.value("mode").toInt());
    result.host = fields.value("host").toString();
    result.port = fields.value("port", 22).toInt();
    result.user = fields.value("user").toString();
    result.identityFile = fields.value("identityFile").toString();
    const QString id = fields.value("passwordId").toString();
    const bool legacy = fields.value("legacyPassword").toBool();
    if (id.isEmpty() && !legacy) {
        return result;
    }
    CachedAuth saved;
    const bool found = legacy ? loadCachedAuth(&saved) : loadPassword(id, &saved);
    if (found && sameDestination(result, saved.ssh)) {
        result.password = saved.ssh.password;
    } else if (needsAuthorization) {
        *needsAuthorization = true;
    }
    return result;
}

bool authorizeMacSshSettings(QString* error)
{
    QSettings prefs(uiSettingsPath({}), QSettings::IniFormat);
    const QString id = prefs.value(connectionKey()).toMap().value("passwordId").toString();
    if (id.isEmpty()) {
        return authorizeMacKeychainAccess(error);
    }
    CachedAuth saved;
    return loadPassword(id, &saved, true, error);
}

bool storeSshSettings(const SshSettings& settings, QString* error)
{
    QSettings prefs(uiSettingsPath({}), QSettings::IniFormat);
    QLockFile lock(editLockPath(prefs));
    if (!lock.tryLock(1000)) {
        *error = QStringLiteral("SSH settings are being updated. Try again.");
        return false;
    }
    prefs.sync();
    const QString key = connectionKey();
    const QVariant previous = prefs.value(key);
    const QString oldId = previous.toMap().value("passwordId").toString();
    auto fields = connectionFields(settings);
    QString newId;
    if (!settings.password.isEmpty()) {
        CachedAuth old;
        if (!oldId.isEmpty() && loadPassword(oldId, &old)
            && sameDestination(settings, old.ssh) && settings.password == old.ssh.password) {
            newId = oldId;
        } else {
            CachedAuth next;
            next.ssh = settings;
            newId = createMacSshSecret(serializeAuthPayload(next), false, error);
            if (newId.isEmpty()) {
                return false;
            }
        }
        fields.insert("passwordId", newId);
    }
    // Publish the new destination and its password reference together, after
    // the new item exists. The old combined EAST/SSH item is never overwritten.
    prefs.setValue(key, fields);
    prefs.sync();
    if (prefs.status() != QSettings::NoError) {
        if (previous.isValid()) {
            prefs.setValue(key, previous);
        } else {
            prefs.remove(key);
        }
        if (!newId.isEmpty() && newId != oldId) {
            removeMacSshSecret(newId, false);
        }
        *error = QStringLiteral("Could not write SSH connection settings.");
        return false;
    }
    if (!oldId.isEmpty() && oldId != newId) {
        removeMacSshSecret(oldId, false);
    }
    return true;
}

QString macSshDestination(const SshSettings& settings)
{
    return QString::fromUtf8(QJsonDocument(QJsonArray{settings.host, settings.port, settings.user})
                                 .toJson(QJsonDocument::Compact));
}
