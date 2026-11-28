// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QKeySequence>
#include <QString>
#include <QVector>

enum class ShortcutCommand {
    NewTab,
    CloseTab,
    NewWindow,
    CloseWindow,
    Tab1,
    Tab2,
    Tab3,
    Tab4,
    Tab5,
    Tab6,
    Tab7,
    Tab8,
    Tab9,
    OpenFile,
    OpenRecentFiles,
    OpenWebMenu,
    Save,
    GlobalRate,
    GlobalLayout,
    GlobalExport,
    PointMode,
    ZoomMode,
    FocusShot,
    RefreshData,
    ToggleRefresh,
    MaximizePanel,
    ResetCurrentScale,
    ResetAllScales,
    ShowAllPanels,
    SameXScale,
    SameYScale,
    PreviousShot,
    NextShot,
    LatestShot,
    PointPrevious,
    PointNext,
    PanelLeft,
    PanelDown,
    PanelUp,
    PanelRight,
    PanelRate,
    PanelSourceSetup,
    PanelExport,
    PanelSetup,
    Escape,
    MenuLeft,
    MenuDown,
    MenuUp,
    MenuRight,
    MenuActivate,
};

inline bool isTabShortcut(ShortcutCommand command)
{
    return command >= ShortcutCommand::NewTab && command <= ShortcutCommand::Tab9;
}

struct ShortcutBinding {
    ShortcutCommand command;
    QString id;
    QString category;
    QString label;
    QKeySequence sequence;
    QKeySequence alternative;
};

QVector<ShortcutBinding> defaultShortcutBindings();
QVector<ShortcutBinding> loadShortcutBindings(const QString& rootPath);
void saveShortcutBindings(const QString& rootPath,
                          const QVector<ShortcutBinding>& bindings);
QString shortcutPlatformName();
QString shortcutPlatformDescription();
QString nativeShortcutText(const QKeySequence& sequence);
