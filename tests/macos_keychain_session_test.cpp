// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/credential_store.hpp"

#include "ui/login_dialog.hpp"
#include "ui/main_window/main_window.hpp"
#include "ui/ssh_dialog.hpp"

#include <QAction>
#include <QApplication>
#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <Security/Security.h>

namespace {
int lookups = 0;
int interactiveLookups = 0;
int updates = 0;
int deletions = 0;
Boolean uiAllowed = true;
OSStatus lookupStatus = errSecUserCanceled;
}

// Model the legacy login Keychain and record whether each request may show UI.
OSStatus SecKeychainGetUserInteractionAllowed(Boolean* value)
{
    *value = uiAllowed;
    return errSecSuccess;
}

OSStatus SecKeychainSetUserInteractionAllowed(Boolean value)
{
    uiAllowed = value;
    return errSecSuccess;
}

OSStatus SecItemUpdate(CFDictionaryRef, CFDictionaryRef)
{
    ++updates;
    return uiAllowed ? errSecSuccess : errSecInteractionNotAllowed;
}

OSStatus SecItemDelete(CFDictionaryRef)
{
    ++deletions;
    return uiAllowed ? errSecSuccess : errSecInteractionNotAllowed;
}

OSStatus SecItemCopyMatching(CFDictionaryRef, CFTypeRef* result)
{
    ++lookups;
    if (uiAllowed) {
        ++interactiveLookups;
    } else if (lookupStatus != errSecSuccess) {
        return errSecInteractionNotAllowed;
    }
    if (lookupStatus == errSecSuccess) {
        const QByteArray value("test credential");
        *result = CFDataCreate(nullptr,
                               reinterpret_cast<const UInt8*>(value.constData()),
                               value.size());
    }
    return lookupStatus;
}

static bool openToolbarDialog(MainWindow& window, const QString& actionText)
{
    for (auto* action : window.findChildren<QAction*>()) {
        if (action->text() != actionText) {
            continue;
        }
        bool opened = false;
        QTimer inspect;
        inspect.setSingleShot(true);
        QObject::connect(&inspect, &QTimer::timeout, [&] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (dialog) {
                opened = actionText == "Login" ? qobject_cast<LoginDialog*>(dialog) != nullptr
                                               : qobject_cast<SshDialog*>(dialog) != nullptr;
                dialog->reject();
            }
        });
        inspect.start(0);
        action->trigger();
        return opened;
    }
    return false;
}

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);
    app.setOrganizationName("MdsScopeTests");
    app.setApplicationName("macos_keychain_session_test");
    beginMacKeychainSession();
    if (interactiveLookups != 0 || !uiAllowed || !macKeychainNeedsUserAction()) {
        qCritical("Startup must defer authorization and restore the native UI policy");
        return 1;
    }
    QByteArray payload;
    QString error;
    for (int i = 0; i < 4; ++i) {
        if (readNativeCredential(&payload, &error) != CredentialStoreReadResult::AccessDenied
            || !payload.isEmpty() || error.isEmpty() || lookups != 1) {
            qCritical("Automatic reads must honor the declined Keychain request");
            return 1;
        }
    }
    QTemporaryDir root;
    QFile api(root.filePath("APIurl"));
    if (!root.isValid() || !api.open(QIODevice::WriteOnly) || api.write("http://127.0.0.1:9") < 0) {
        return 1;
    }
    api.close();
    {
        MainWindow window(root.path());
        window.show();
        if (!openToolbarDialog(window, "Login") || !openToolbarDialog(window, "SSH remote access")
            || interactiveLookups != 0 || lookups != 1) {
            qCritical("Opening the toolbar dialogs must never request Keychain authorization");
            return 1;
        }
    }
    if (!useMacCredentialForCurrentSession("session token")
        || readNativeCredential(&payload) != CredentialStoreReadResult::Found || payload != "session token"
        || writeNativeCredential("overwrite") || removeNativeCredential() || updates || deletions) {
        qCritical("Signing in for the session must preserve the protected item");
        return 1;
    }
    if (authorizeMacKeychainAccess(&error) || lookups != 2 || interactiveLookups != 1
        || readNativeCredential(&payload) != CredentialStoreReadResult::Found || payload != "session token") {
        qCritical("An explicit retry must report a second denial");
        return 1;
    }
    lookupStatus = errSecSuccess;
    if (!authorizeMacKeychainAccess(&error) || lookups != 3 || interactiveLookups != 2
        || macKeychainNeedsUserAction()) {
        qCritical("Explicitly authorizing saved credentials must recover from a denial");
        return 1;
    }
    for (int i = 0; i < 4; ++i) {
        if (!authorizeMacKeychainAccess(&error)
            || readNativeCredential(&payload) != CredentialStoreReadResult::Found
            || payload != "test credential" || lookups != 3) {
            qCritical("An authorized session must reuse the Keychain result");
            return 1;
        }
    }
    if (writeNativeCredential("new credential", &error) || removeNativeCredential()
        || !uiAllowed || updates != 1 || deletions != 1) {
        qCritical("Writes and removals must never request native UI");
        return 1;
    }
    uiAllowed = false;
    beginMacKeychainSession();
    if (uiAllowed || macKeychainNeedsUserAction()
        || readNativeCredential(&payload) != CredentialStoreReadResult::Found) {
        qCritical("A trusted account must restore even when native UI was already disabled");
        return 1;
    }
    return 0;
}
