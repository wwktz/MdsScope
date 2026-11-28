// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QWidget>
#include <functional>

#include "main_window/shortcut_settings.hpp"

class MainWindow;
class SshTunnelManager;
class QHBoxLayout;
class QStackedWidget;
class QTabBar;
class QToolButton;

class WorkspaceWindow final : public QWidget {
    Q_OBJECT
public:
    explicit WorkspaceWindow(QString rootPath, SshTunnelManager* tunnel = nullptr);
    void applyShortcutBindings(const QVector<ShortcutBinding>& bindings);
    void addTab();

signals:
    void newWindowRequested();
    void apiLoginChanged(MainWindow* source);
    void shortcutsChanged(const QVector<ShortcutBinding>& bindings);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool event(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    void closeTab(int index);
    void updateTitleBar();
    Qt::Edges resizeEdges(QPoint position) const;

    QString rootPath_;
    QWidget* header_;
    QHBoxLayout* headerLayout_;
    QTabBar* tabs_;
    QStackedWidget* pages_;
    SshTunnelManager* tunnel_;
    QToolButton* maximize_ = nullptr;
    bool customFrame_ = false;
};

// Owns the top-level windows and the SSH transport shared by their tabs.
class WorkspaceWindows final : public QObject {
public:
    explicit WorkspaceWindows(QString rootPath, std::function<void(QWidget*)> configure = {});
    ~WorkspaceWindows() override;
    WorkspaceWindow* openWindow();

private:
    QString rootPath_;
    std::function<void(QWidget*)> configure_;
    QList<WorkspaceWindow*> windows_;
    SshTunnelManager* tunnel_;
};
