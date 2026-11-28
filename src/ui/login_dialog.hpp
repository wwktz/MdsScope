// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>
#include <QHash>
#include <QString>

class SshTunnelManager;
class QLabel;
class QLineEdit;
class QPushButton;
class QCheckBox;

class LoginDialog final : public QDialog {
    Q_OBJECT

public:
    enum ResultCode {
        Skipped = QDialog::Accepted + 1,
        LoggedOut,
    };

    explicit LoginDialog(QString rootPath,
                         SshTunnelManager& tunnel,
                         QWidget* parent = nullptr,
                         bool allowSkip = false);

private:
    void loadProperties();
    void tryLogin();
    void submitWhenConnected(const QString& userName, const QString& password, bool rememberPassword);
    void logout();

    QString rootPath_;
    SshTunnelManager& tunnel_;
    QHash<QString, QString> properties_;
    QLineEdit* userEdit_ = nullptr;
    QLineEdit* passwordEdit_ = nullptr;
    QCheckBox* rememberPassword_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QPushButton* logoutButton_ = nullptr;
    QPushButton* loginButton_ = nullptr;
    bool loginInProgress_ = false;
};
