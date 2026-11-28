// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#include "credential_store.hpp"

#include <QByteArray>
#include <QMutex>
#include <QScopeGuard>
#include <QUuid>

#include <optional>

#include <Security/Security.h>

namespace {
class CfOwner {
public:
    explicit CfOwner(CFTypeRef value = nullptr)
        : value_(value)
    {
    }

    ~CfOwner()
    {
        if (value_) {
            CFRelease(value_);
        }
    }

    CfOwner(const CfOwner&) = delete;
    CfOwner& operator=(const CfOwner&) = delete;

    [[nodiscard]] CFTypeRef get() const
    {
        return value_;
    }

private:
    CFTypeRef value_;
};

CFStringRef createString(const QByteArray& value)
{
    return CFStringCreateWithBytes(
        kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(value.constData()),
        static_cast<CFIndex>(value.size()),
        kCFStringEncodingUTF8,
        false);
}

QByteArray profileName()
{
    const QByteArray profile =
        qEnvironmentVariable("MDSSCOPE_CREDENTIAL_PROFILE")
            .trimmed()
            .toUtf8();
    return profile.isEmpty()
               ? QByteArrayLiteral("default")
               : profile;
}

CFMutableDictionaryRef createBaseQuery(CFStringRef service = CFSTR("org.mdsscope.credentials"),
                                       const QByteArray& accountName = profileName())
{
    auto* query = CFDictionaryCreateMutable(
        kCFAllocatorDefault,
        0,
        &kCFTypeDictionaryKeyCallBacks,
        &kCFTypeDictionaryValueCallBacks);
    if (!query) {
        return nullptr;
    }

    const CfOwner account(createString(accountName));
    if (!account.get()) {
        CFRelease(query);
        return nullptr;
    }
    CFDictionarySetValue(
        query, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(
        query, kSecAttrService, service);
    CFDictionarySetValue(
        query, kSecAttrAccount, account.get());
    return query;
}

void setStatusError(
    QString* error,
    OSStatus status,
    const QString& operation)
{
    if (error) {
        *error = QStringLiteral("%1 failed (OSStatus %2)")
                     .arg(operation)
                     .arg(static_cast<qlonglong>(status));
    }
}

// File-based login Keychain items can show SecurityAgent even when a query
// specifies kSecUseAuthenticationUIFail. Scope the file-based API to the
// native operation, under session.mutex, and preserve the caller's setting.
template<typename Operation>
OSStatus withoutKeychainUI(Operation operation)
{
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    Boolean allowed = false;
    if (SecKeychainGetUserInteractionAllowed(&allowed) != errSecSuccess) {
        return errSecInteractionNotAllowed;
    }
    if (!allowed) {
        return operation();
    }
    if (SecKeychainSetUserInteractionAllowed(false) != errSecSuccess) {
        return errSecInteractionNotAllowed;
    }
    const auto restore = qScopeGuard([] { SecKeychainSetUserInteractionAllowed(true); });
#pragma clang diagnostic pop
    return operation();
}

struct KeychainSession {
    QMutex mutex;
    std::optional<CredentialStoreReadResult> result;
    QByteArray payload;
    QString error;
};

KeychainSession session;
// All legacy Keychain calls share session.mutex because the no-UI switch is process-wide.
const CFStringRef apiService = CFSTR("org.mdsscope.api.credentials");
std::optional<CredentialStoreReadResult> apiRecord;
QByteArray apiPayload;
std::optional<QByteArray> sessionLogin;
bool temporaryLogin = false;

CredentialStoreReadResult readKeychainItem(
    QByteArray* payload,
    QString* error,
    bool allowAuthorization,
    CFStringRef service = CFSTR("org.mdsscope.credentials"),
    const QByteArray& account = profileName())
{
    if (!payload) {
        if (error) {
            *error = QStringLiteral("Missing output buffer");
        }
        return CredentialStoreReadResult::Error;
    }

    const CfOwner query(createBaseQuery(service, account));
    if (!query.get()) {
        if (error) {
            *error =
                QStringLiteral("Could not create Keychain query");
        }
        return CredentialStoreReadResult::Error;
    }
    CFDictionarySetValue(
        static_cast<CFMutableDictionaryRef>(
            const_cast<void*>(query.get())),
        kSecReturnData,
        kCFBooleanTrue);
    CFDictionarySetValue(
        static_cast<CFMutableDictionaryRef>(
            const_cast<void*>(query.get())),
        kSecMatchLimit,
        kSecMatchLimitOne);

    CFTypeRef result = nullptr;
    const auto lookup = [&] {
        return SecItemCopyMatching(static_cast<CFDictionaryRef>(query.get()), &result);
    };
    const OSStatus status = allowAuthorization ? lookup() : withoutKeychainUI(lookup);
    const CfOwner resultOwner(result);
    if (status == errSecItemNotFound) {
        return CredentialStoreReadResult::NotFound;
    }
    if (status == errSecUserCanceled || status == errSecAuthFailed
        || status == errSecInteractionNotAllowed) {
        if (error) {
            *error = QStringLiteral("Keychain access was not granted.");
        }
        return CredentialStoreReadResult::AccessDenied;
    }
    if (status != errSecSuccess
        || !result
        || CFGetTypeID(result) != CFDataGetTypeID()) {
        setStatusError(
            error, status, QStringLiteral("Keychain lookup"));
        return CredentialStoreReadResult::Error;
    }

    const auto* data = static_cast<CFDataRef>(result);
    const CFIndex size = CFDataGetLength(data);
    if (size <= 0) {
        if (error) {
            *error =
                QStringLiteral("Stored Keychain value is empty");
        }
        return CredentialStoreReadResult::Error;
    }
    *payload = QByteArray(
        reinterpret_cast<const char*>(CFDataGetBytePtr(data)),
        static_cast<qsizetype>(size));
    return CredentialStoreReadResult::Found;
}

bool needsAuthorization()
{
    return session.result == CredentialStoreReadResult::AccessDenied
           || session.result == CredentialStoreReadResult::Error;
}
}

QString credentialStoreName()
{
    return QStringLiteral("macOS Keychain");
}

void beginMacKeychainSession()
{
    QMutexLocker lock(&session.mutex);
    apiRecord.reset();
    apiPayload.clear();
    sessionLogin.reset();
    temporaryLogin = false;
    session.payload.clear();
    session.error.clear();
    session.result = readKeychainItem(&session.payload, &session.error, false);
}

bool macKeychainNeedsUserAction()
{
    QMutexLocker lock(&session.mutex);
    return needsAuthorization();
}

bool useMacCredentialForCurrentSession(const QByteArray& payload)
{
    QMutexLocker lock(&session.mutex);
    if (!session.result) {
        return false;
    }
    session.payload = payload;
    return true;
}

bool authorizeMacKeychainAccess(QString* error)
{
    QMutexLocker lock(&session.mutex);
    if (!needsAuthorization()) {
        return true;
    }
    QByteArray saved;
    const auto result = readKeychainItem(&saved, error, true);
    if (result != CredentialStoreReadResult::Found && result != CredentialStoreReadResult::NotFound) {
        return false;
    }
    session.result = result;
    session.payload = saved;
    session.error.clear();
    return true;
}

CredentialStoreReadResult readNativeCredential(QByteArray* payload, QString* error)
{
    QMutexLocker lock(&session.mutex);
    if (!session.result || !payload) {
        return readKeychainItem(payload, error, false);
    }
    *payload = session.payload;
    // A manual sign-in can supply a session token while the saved item is locked.
    if (!payload->isEmpty()) {
        if (error) {
            error->clear();
        }
        return CredentialStoreReadResult::Found;
    }
    if (error) {
        *error = session.error;
    }
    return *session.result;
}

namespace {
OSStatus storeItem(CFStringRef service, const QByteArray& payload)
{
    const CfOwner query(createBaseQuery(service));
    const CfOwner data(CFDataCreate(
        kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(payload.constData()),
        static_cast<CFIndex>(payload.size())));
    if (!query.get() || !data.get()) {
        return errSecAllocate;
    }

    const void* attributeKeys[] = {kSecValueData};
    const void* attributeValues[] = {data.get()};
    const CfOwner attributes(CFDictionaryCreate(
        kCFAllocatorDefault,
        attributeKeys,
        attributeValues,
        1,
        &kCFTypeDictionaryKeyCallBacks,
        &kCFTypeDictionaryValueCallBacks));
    if (!attributes.get()) {
        return errSecAllocate;
    }
    auto* item = static_cast<CFMutableDictionaryRef>(const_cast<void*>(query.get()));
    const OSStatus updated = SecItemUpdate(item, static_cast<CFDictionaryRef>(attributes.get()));
    if (updated != errSecItemNotFound) {
        return updated;
    }
    CFDictionarySetValue(item, kSecValueData, data.get());
    const OSStatus added = SecItemAdd(item, nullptr);
    if (added == errSecDuplicateItem) {
        CFDictionaryRemoveValue(item, kSecValueData);
        return SecItemUpdate(item, static_cast<CFDictionaryRef>(attributes.get()));
    }
    return added;
}

void readApiRecord()
{
    if (!apiRecord) {
        apiRecord = readKeychainItem(&apiPayload, nullptr, false, apiService);
    }
}
}

CredentialStoreReadResult readMacApiCredential(QByteArray* payload)
{
    QMutexLocker lock(&session.mutex);
    if (sessionLogin) {
        *payload = *sessionLogin;
        return CredentialStoreReadResult::Found;
    }
    readApiRecord();
    *payload = apiPayload;
    return *apiRecord;
}

bool macApiNeedsUserAction()
{
    QMutexLocker lock(&session.mutex);
    readApiRecord();
    if (*apiRecord == CredentialStoreReadResult::NotFound) {
        return needsAuthorization();
    }
    return *apiRecord == CredentialStoreReadResult::AccessDenied || *apiRecord == CredentialStoreReadResult::Error;
}

bool authorizeMacApiAccess(QString* error)
{
    QMutexLocker lock(&session.mutex);
    readApiRecord();
    if (*apiRecord == CredentialStoreReadResult::NotFound) {
        lock.unlock();
        if (!authorizeMacKeychainAccess(error)) return false;
        lock.relock();
        sessionLogin.reset();
        return true;
    }
    if (*apiRecord != CredentialStoreReadResult::Found) {
        apiRecord = readKeychainItem(&apiPayload, error, true, apiService);
    }
    if (*apiRecord != CredentialStoreReadResult::Found) return false;
    sessionLogin.reset();
    return true;
}

void useMacApiSession(const QByteArray& payload, bool temporary)
{
    QMutexLocker lock(&session.mutex);
    sessionLogin = payload;
    temporaryLogin = temporary;
}

bool signOutTemporaryMacLogin()
{
    QMutexLocker lock(&session.mutex);
    if (!sessionLogin || !temporaryLogin) return false;
    sessionLogin = QByteArray{};
    return true;
}

bool saveMacApiCredential(const QByteArray& payload, bool interactive, QString* error)
{
    QMutexLocker lock(&session.mutex);
    const auto write = [&] { return storeItem(apiService, payload); };
    const OSStatus status = interactive ? write() : withoutKeychainUI(write);
    if (status != errSecSuccess) {
        setStatusError(error, status, QStringLiteral("Keychain save"));
        return false;
    }
    apiRecord = CredentialStoreReadResult::Found;
    apiPayload = payload;
    sessionLogin.reset();
    return true;
}

bool writeNativeCredential(const QByteArray& payload, QString* error)
{
    QMutexLocker lock(&session.mutex);
    if (needsAuthorization()) {
        if (error) *error = session.error;
        return false;
    }
    const OSStatus status = withoutKeychainUI([&] { return storeItem(CFSTR("org.mdsscope.credentials"), payload); });
    if (status != errSecSuccess) {
        setStatusError(
            error, status, QStringLiteral("Keychain save"));
        return false;
    }
    if (session.result) {
        session.payload = payload;
        session.result = CredentialStoreReadResult::Found;
        session.error.clear();
    }
    return true;
}

bool removeNativeCredential(QString* error)
{
    QMutexLocker lock(&session.mutex);
    const CfOwner query(createBaseQuery());
    if (!query.get()) {
        if (error) {
            *error =
                QStringLiteral("Could not create Keychain query");
        }
        return false;
    }
    if (needsAuthorization()) {
        if (error) {
            *error = session.error;
        }
        return false;
    }
    const OSStatus status = withoutKeychainUI([&] {
        return SecItemDelete(static_cast<CFDictionaryRef>(query.get()));
    });
    if (status != errSecSuccess
        && status != errSecItemNotFound) {
        setStatusError(
            error, status, QStringLiteral("Keychain removal"));
        return false;
    }
    if (session.result) {
        session.payload.clear();
        session.result = CredentialStoreReadResult::NotFound;
        session.error.clear();
    }
    return true;
}

namespace {
CFStringRef sshSecretService(bool testing)
{
    return testing ? CFSTR("org.mdsscope.ssh.test") : CFSTR("org.mdsscope.ssh.password");
}

QByteArray sshAccount(const QString& id)
{
    return profileName().toHex() + '/' + id.toUtf8();
}
}

QString createMacSshSecret(const QByteArray& value, bool testing, QString* error)
{
    QMutexLocker lock(&session.mutex);
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const CfOwner query(createBaseQuery(sshSecretService(testing), sshAccount(id)));
    const CfOwner data(CFDataCreate(nullptr, reinterpret_cast<const UInt8*>(value.constData()), value.size()));
    if (!query.get() || !data.get()) {
        setStatusError(error, errSecAllocate, QStringLiteral("Keychain save"));
        return {};
    }
    auto* item = static_cast<CFMutableDictionaryRef>(const_cast<void*>(query.get()));
    CFDictionarySetValue(item, kSecValueData, data.get());
    const OSStatus status = withoutKeychainUI([&] { return SecItemAdd(item, nullptr); });
    if (status != errSecSuccess) {
        setStatusError(error, status, QStringLiteral("Keychain save"));
        return {};
    }
    return id;
}

bool readMacSshSecret(const QString& id, bool testing, QByteArray* data, bool authorize, QString* error)
{
    QMutexLocker lock(&session.mutex);
    return !QUuid(id).isNull()
           && readKeychainItem(data, error, authorize, sshSecretService(testing), sshAccount(id))
                  == CredentialStoreReadResult::Found;
}

void removeMacSshSecret(const QString& id, bool testing)
{
    if (QUuid(id).isNull()) {
        return;
    }
    QMutexLocker lock(&session.mutex);
    const CfOwner query(createBaseQuery(sshSecretService(testing), sshAccount(id)));
    if (query.get()) {
        withoutKeychainUI([&] { return SecItemDelete(static_cast<CFDictionaryRef>(query.get())); });
    }
}
