// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/credential_store.hpp"
#include "core/api_auth.hpp"
#include "core/app_paths.hpp"
#include "core/ssh_settings.hpp"

#include "ui/login_dialog.hpp"
#include "ui/main_window/main_window.hpp"
#include "ui/ssh_dialog.hpp"

#include <QAction>
#include <QApplication>
#include <QFile>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QPushButton>
#include <QStandardPaths>
#include <QSettings>
#include <QUuid>
#include <QTemporaryDir>
#include <QTimer>
#include <Security/Security.h>

namespace {
QHash<QString, QByteArray> sshPasswords;
QByteArray rememberedApi;
bool denyApiWrites = false;
bool isApiItem(CFDictionaryRef query)
{
    return CFEqual(CFDictionaryGetValue(query, kSecAttrService), CFSTR("org.mdsscope.api.credentials"));
}

QString sshAccount(CFDictionaryRef query)
{
    const auto service = CFDictionaryGetValue(query, kSecAttrService);
    if (!service || !CFEqual(service, CFSTR("org.mdsscope.ssh.password"))) {
        return {};
    }
    return QString::fromCFString(static_cast<CFStringRef>(CFDictionaryGetValue(query, kSecAttrAccount)));
}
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

OSStatus SecItemUpdate(CFDictionaryRef query, CFDictionaryRef attributes)
{
    if (isApiItem(query)) {
        if (denyApiWrites) return errSecAuthFailed;
        if (rememberedApi.isEmpty()) return errSecItemNotFound;
        rememberedApi = QByteArray::fromCFData(static_cast<CFDataRef>(CFDictionaryGetValue(attributes, kSecValueData)));
        return errSecSuccess;
    }
    ++updates;
    return uiAllowed ? errSecSuccess : errSecInteractionNotAllowed;
}

OSStatus SecItemAdd(CFDictionaryRef query, CFTypeRef*)
{
    if (isApiItem(query)) {
        rememberedApi = QByteArray::fromCFData(static_cast<CFDataRef>(CFDictionaryGetValue(query, kSecValueData)));
        return errSecSuccess;
    }
    const QString account = sshAccount(query);
    if (account.isEmpty() || uiAllowed) {
        return errSecParam;
    }
    const auto data = static_cast<CFDataRef>(CFDictionaryGetValue(query, kSecValueData));
    sshPasswords.insert(account, QByteArray::fromCFData(data));
    return errSecSuccess;
}

OSStatus SecItemDelete(CFDictionaryRef query)
{
    const QString account = sshAccount(query);
    if (!account.isEmpty()) {
        return sshPasswords.remove(account) ? errSecSuccess : errSecItemNotFound;
    }
    ++deletions;
    return uiAllowed ? errSecSuccess : errSecInteractionNotAllowed;
}

OSStatus SecItemCopyMatching(CFDictionaryRef query, CFTypeRef* result)
{
    if (isApiItem(query)) {
        if (rememberedApi.isEmpty()) return errSecItemNotFound;
        *result = rememberedApi.toCFData();
        return errSecSuccess;
    }
    const QString account = sshAccount(query);
    if (!account.isEmpty()) {
        if (!sshPasswords.contains(account)) {
            return errSecItemNotFound;
        }
        *result = sshPasswords.value(account).toCFData();
        return errSecSuccess;
    }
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
                if (auto* login = qobject_cast<LoginDialog*>(dialog)) {
                    auto* remember = login->findChild<QCheckBox*>();
                    opened = opened && remember && remember->isEnabled();
                }
                if (auto* ssh = qobject_cast<SshDialog*>(dialog)) {
                    for (auto* field : ssh->findChildren<QLineEdit*>()) {
                        opened = opened && field->isEnabled();
                    }
                    auto* buttons = ssh->findChild<QDialogButtonBox*>();
                    opened = opened && buttons && buttons->button(QDialogButtonBox::Save)->isEnabled();
                    for (auto* button : ssh->findChildren<QPushButton*>()) {
                        if (button->text() == "Test Connection") {
                            opened = opened && button->isEnabled();
                        }
                    }
                }
                dialog->reject();
            }
        });
        inspect.start(0);
        action->trigger();
        QApplication::processEvents();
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
    const auto profile = "mdsscope-test-" + QUuid::createUuid().toByteArray(QUuid::WithoutBraces);
    qputenv("MDSSCOPE_CREDENTIAL_PROFILE", profile);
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
    SshSettings replacement;
    replacement.mode = SshMode::Always;
    replacement.host = "ssh-fixture";
    replacement.user = "fixture-user";
    replacement.password = "fixture-password";
    bool blocked = true;
    if (!storeSshSettings(replacement, &error)
        || loadSshSettings(&blocked).password != replacement.password || blocked
        || !macKeychainNeedsUserAction() || sshPasswords.size() != 1 || interactiveLookups != 0) {
        qCritical("Saving a new SSH connection must work independently of the protected login");
        return 1;
    }
    replacement.host = "new-ssh-fixture";
    replacement.password.clear();
    if (!storeSshSettings(replacement, &error) || loadSshSettings(&blocked).host != replacement.host
        || blocked || !sshPasswords.isEmpty()) {
        qCritical("Replacing password authentication with SSH keys must retire the SSH-only secret");
        return 1;
    }
    QSettings(uiSettingsPath({}), QSettings::IniFormat).remove("ssh/connection-" + profile.toHex());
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
    lookupStatus = errSecUserCanceled;
    uiAllowed = true;
    beginMacKeychainSession();
    CachedAuth original, replacementAccount, restored;
    original.userName = "first";
    original.token = "first-token";
    original.password = "first-password";
    replacementAccount.userName = "second";
    replacementAccount.token = "second-token";
    replacementAccount.password = "second-password";
    if (!macApiNeedsUserAction() || !rememberMacApiLogin(original, &error)
        || !rememberMacApiLogin(replacementAccount, &error)) return 1;
    useApiLoginForSession("temporary", "session-token");
    if (!loadApiAuth(&restored) || restored.userName != "temporary"
        || !clearCachedApiAuth() || loadApiAuth(&restored)) return 1;
    beginMacKeychainSession();
    if (macApiNeedsUserAction() || !loadApiAuth(&restored) || restored.userName != "second"
        || restored.token != "second-token" || restored.password != "second-password") return 1;
    denyApiWrites = true;
    if (rememberMacApiLogin(original, &error)) return 1;
    beginMacKeychainSession();
    if (!loadApiAuth(&restored) || restored.userName != "second") return 1;
    denyApiWrites = false;
    if (!clearCachedApiAuth()) return 1;
    beginMacKeychainSession();
    if (loadApiAuth(&restored) || macApiNeedsUserAction()) return 1;
    return 0;
}
