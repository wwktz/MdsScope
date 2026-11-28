// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/app_paths.hpp"
#include "shortcut_settings.hpp"

#include <QSettings>

namespace {
QKeySequence shortcut(const char* portableText)
{
    return QKeySequence::fromString(
        QString::fromLatin1(portableText),
        QKeySequence::PortableText);
}

QString shortcutSettingsGroup()
{
    return QStringLiteral("shortcuts/%1")
        .arg(shortcutPlatformName().toLower());
}

QKeySequence macAlternative(const char* text)
{
#ifdef Q_OS_MACOS
    return shortcut(text);
#else
    Q_UNUSED(text);
    return {};
#endif
}

ShortcutBinding workspaceShortcut(ShortcutCommand command, const QString& id,
                                 const QString& category, const QString& label,
                                 const QString& keys)
{
    auto control = QKeySequence::fromString("Ctrl+" + keys, QKeySequence::PortableText);
#ifdef Q_OS_MACOS
    return {command, id, category, label, control, {}};
#else
#ifdef Q_OS_LINUX
    // Ctrl+L already steps to the next shot on Linux.
    if (category == QStringLiteral("Current panel")) {
        control = QKeySequence::fromString("Alt+" + keys, QKeySequence::PortableText);
    }
#endif
    const auto super = QKeySequence::fromString("Meta+" + keys, QKeySequence::PortableText);
    return {command, id, category, label, super, control};
#endif
}

}

QVector<ShortcutBinding> defaultShortcutBindings()
{
#ifdef Q_OS_LINUX
    const QKeySequence previousShot = shortcut("Ctrl+H");
    const QKeySequence nextShot = shortcut("Ctrl+L");
    const QKeySequence latestShot = shortcut("Ctrl+Shift+L");
    const QKeySequence pointPrevious = shortcut("H");
    const QKeySequence pointNext = shortcut("L");
    const QKeySequence panelLeft = shortcut("H");
    const QKeySequence panelDown = shortcut("J");
    const QKeySequence panelUp = shortcut("K");
    const QKeySequence panelRight = shortcut("L");
    const QKeySequence escape = shortcut("J, K");
    const QKeySequence escapeAlternative = shortcut("Esc");
    const QKeySequence menuLeft = shortcut("H");
    const QKeySequence menuDown = shortcut("J");
    const QKeySequence menuUp = shortcut("K");
    const QKeySequence menuRight = shortcut("L");
#else
    const QKeySequence previousShot = shortcut("Ctrl+Left");
    const QKeySequence nextShot = shortcut("Ctrl+Right");
    const QKeySequence latestShot = shortcut("Ctrl+Shift+Right");
    const QKeySequence pointPrevious = shortcut("Left");
    const QKeySequence pointNext = shortcut("Right");
    const QKeySequence panelLeft = shortcut("Left");
    const QKeySequence panelDown = shortcut("Down");
    const QKeySequence panelUp = shortcut("Up");
    const QKeySequence panelRight = shortcut("Right");
    const QKeySequence escape = shortcut("Esc");
    const QKeySequence escapeAlternative = macAlternative("J, K");
    const QKeySequence menuLeft = shortcut("Left");
    const QKeySequence menuDown = shortcut("Down");
    const QKeySequence menuUp = shortcut("Up");
    const QKeySequence menuRight = shortcut("Right");
#endif

#ifdef Q_OS_MACOS
    // Qt's portable Ctrl maps to the Mac's Command key.
    const QKeySequence maximizePanel = shortcut("Ctrl+F");
#else
    const QKeySequence maximizePanel = shortcut("Ctrl+M");
#endif

    QVector<ShortcutBinding> bindings{
        {ShortcutCommand::OpenFile, "open_file", "General", "Open file", shortcut("Ctrl+O"), {}},
        {ShortcutCommand::OpenRecentFiles, "open_recent_files", "General", "Open recent files", shortcut("Ctrl+Shift+O"), {}},
        {ShortcutCommand::Save, "save", "General", "Save", shortcut("Ctrl+S"), {}},
        {ShortcutCommand::PointMode, "point_mode", "General", "Point mode", shortcut("Ctrl+P"), {}},
        {ShortcutCommand::ZoomMode, "zoom_mode", "General", "Zoom / Move mode", shortcut("Ctrl+Z"), {}},
        {ShortcutCommand::ToggleRefresh, "toggle_refresh", "General", "Stop / Continue", shortcut("Space"), {}},
        {ShortcutCommand::MenuActivate, "menu_activate", "General", "Enter / activate", shortcut("Enter"), macAlternative("I")},
        // Keep the historical settings id so existing custom bindings remain
        // valid now that this command behaves as a general Escape equivalent.
        {ShortcutCommand::Escape, "exit_point", "General", "Escape / cancel", escape, escapeAlternative},

        workspaceShortcut(ShortcutCommand::GlobalRate, "global_rate", "Global", "Global Rate", "G, R"),
        workspaceShortcut(ShortcutCommand::GlobalLayout, "global_layout", "Global", "Layout setup", "G, L"),
        workspaceShortcut(ShortcutCommand::GlobalExport, "global_export", "Global", "Export data", "G, E"),
        workspaceShortcut(ShortcutCommand::OpenWebMenu, "open_web_menu", "Global", "Open web menu", "G, W"),
        workspaceShortcut(ShortcutCommand::FocusShot, "focus_shot", "Global", "Focus shot input", "G, I"),
        workspaceShortcut(ShortcutCommand::RefreshData, "refresh_data", "Global", "Refresh data", "G, F"),

        {ShortcutCommand::MaximizePanel, "maximize_panel", "Panel", "Maximize panel", maximizePanel, {}},
        {ShortcutCommand::ResetCurrentScale, "reset_current_scale", "Panel", "Reset current scale", shortcut("Ctrl+R, C"), {}},
        {ShortcutCommand::ResetAllScales, "reset_all_scales", "Panel", "Reset all scales", shortcut("Ctrl+R, A"), {}},
        {ShortcutCommand::ShowAllPanels, "show_all_panels", "Panel", "Show all panels", shortcut("Ctrl+A"), {}},
        {ShortcutCommand::SameXScale, "same_x_scale", "Panel", "All same X scale", shortcut("Ctrl+X"), {}},
        {ShortcutCommand::SameYScale, "same_y_scale", "Panel", "All same Y scale", shortcut("Ctrl+Y"), {}},

        {ShortcutCommand::PreviousShot, "previous_shot", "Shot", "Previous shot", previousShot, {}},
        {ShortcutCommand::NextShot, "next_shot", "Shot", "Next shot", nextShot, {}},
        {ShortcutCommand::LatestShot, "latest_shot", "Shot", "Latest shot", latestShot, {}},

        {ShortcutCommand::PointPrevious, "point_previous", "Point tracking", "Move Point left", pointPrevious, macAlternative("H")},
        {ShortcutCommand::PointNext, "point_next", "Point tracking", "Move Point right", pointNext, macAlternative("L")},

        {ShortcutCommand::PanelLeft, "panel_left", "Panel navigation", "Select panel left", panelLeft, macAlternative("H")},
        {ShortcutCommand::PanelDown, "panel_down", "Panel navigation", "Select panel down", panelDown, macAlternative("J")},
        {ShortcutCommand::PanelUp, "panel_up", "Panel navigation", "Select panel up", panelUp, macAlternative("K")},
        {ShortcutCommand::PanelRight, "panel_right", "Panel navigation", "Select panel right", panelRight, macAlternative("L")},

        workspaceShortcut(ShortcutCommand::PanelRate, "panel_rate", "Current panel", "Rate", "L, R"),
        workspaceShortcut(ShortcutCommand::PanelSourceSetup, "panel_source_setup", "Current panel", "Source setup", "L, S"),
        workspaceShortcut(ShortcutCommand::PanelExport, "panel_export", "Current panel", "Export", "L, E"),
        workspaceShortcut(ShortcutCommand::PanelSetup, "panel_setup", "Current panel", "Panel setup", "L, P"),

        {ShortcutCommand::MenuLeft, "menu_left", "Popup menu navigation", "Move left / close submenu", menuLeft, {}},
        {ShortcutCommand::MenuDown, "menu_down", "Popup menu navigation", "Move down", menuDown, {}},
        {ShortcutCommand::MenuUp, "menu_up", "Popup menu navigation", "Move up", menuUp, {}},
        {ShortcutCommand::MenuRight, "menu_right", "Popup menu navigation", "Move right / open submenu", menuRight, {}},
    };
    bindings.append(workspaceShortcut(ShortcutCommand::NewTab, "new_tab", "Tabs", "New tab", "T"));
    bindings.append(workspaceShortcut(ShortcutCommand::CloseTab, "close_tab", "Tabs", "Close tab", "W"));
    bindings.append(workspaceShortcut(ShortcutCommand::NewWindow, "new_window", "Tabs", "New window", "N"));
    bindings.append(workspaceShortcut(ShortcutCommand::CloseWindow, "close_window", "Tabs", "Close window", "Shift+W"));
    for (int number = 1; number <= 9; ++number) {
        const auto command = static_cast<ShortcutCommand>(static_cast<int>(ShortcutCommand::Tab1) + number - 1);
        bindings.append(workspaceShortcut(command, QStringLiteral("tab_%1").arg(number), "Tabs",
                                          QStringLiteral("Switch to tab %1").arg(number), QString::number(number)));
    }
    return bindings;
}

QVector<ShortcutBinding> loadShortcutBindings(const QString& rootPath)
{
    QVector<ShortcutBinding> bindings = defaultShortcutBindings();
    QSettings settings(uiSettingsPath(rootPath), QSettings::IniFormat);
    settings.beginGroup(shortcutSettingsGroup());
    const int version = settings.value(QStringLiteral("defaults_version")).toInt();
    const bool hasRefreshBinding =
        settings.contains(QStringLiteral("refresh_data"));
    for (ShortcutBinding& binding : bindings) {
        if (!settings.contains(binding.id)) {
            continue;
        }
        QKeySequence storedSequence = QKeySequence::fromString(
            settings.value(binding.id).toString(),
            QKeySequence::PortableText);
#ifdef Q_OS_MACOS
        if (version < 1) {
            const bool oldWeb = binding.command == ShortcutCommand::OpenWebMenu
                && (storedSequence == shortcut("Ctrl+W") || storedSequence == shortcut("Meta+W"));
            const bool oldShot = binding.command == ShortcutCommand::FocusShot
                && storedSequence == shortcut("I");
            const bool oldRefresh = binding.command == ShortcutCommand::RefreshData
                && storedSequence == shortcut("Ctrl+Shift+R");
            const bool oldMaximize = binding.command == ShortcutCommand::MaximizePanel
                && (storedSequence == shortcut("Meta+M") || storedSequence == shortcut("Ctrl+M"));
            if (oldWeb || oldShot || oldRefresh || oldMaximize) {
                storedSequence = binding.sequence;
            }
        }
#endif
        if (version < 2 && binding.category == QStringLiteral("Global")) {
            bool oldDefault = binding.command == ShortcutCommand::GlobalExport && storedSequence == shortcut("Ctrl+E");
#ifndef Q_OS_MACOS
            oldDefault = oldDefault
                || ((binding.command == ShortcutCommand::GlobalRate || binding.command == ShortcutCommand::GlobalLayout)
                    && storedSequence == binding.alternative)
                || (binding.command == ShortcutCommand::OpenWebMenu && storedSequence == shortcut("Ctrl+W"))
                || (binding.command == ShortcutCommand::FocusShot && storedSequence == shortcut("I"))
                || (binding.command == ShortcutCommand::RefreshData && storedSequence == shortcut("Ctrl+Shift+R"));
#endif
            if (oldDefault) {
                storedSequence = binding.sequence;
            }
        }
        if (version < 3 && binding.category == QStringLiteral("Current panel")
            && storedSequence.count() == 2 && storedSequence[0] == shortcut("Ctrl+T")[0]
            && storedSequence[1] == binding.sequence[1]) {
            storedSequence = binding.sequence;
        }
        // Migrate earlier Reset All defaults to the current Reset-then-All
        // sequence while preserving every other customized binding.
        const bool outdatedResetAllDefault =
            binding.command == ShortcutCommand::ResetAllScales
            && ((!hasRefreshBinding
                && storedSequence == shortcut("Ctrl+Shift+R"))
                || storedSequence == shortcut("Ctrl+A, R")
                || storedSequence == shortcut("Ctrl+G, A"));
        const bool outdatedResetCurrentDefault =
            binding.command == ShortcutCommand::ResetCurrentScale
            && storedSequence == shortcut("Ctrl+R");
        if (!outdatedResetAllDefault
            && !outdatedResetCurrentDefault) {
            binding.sequence = storedSequence;
        }
        const QString alternativeKey = binding.id + QStringLiteral("_alternative");
        if (!settings.contains(alternativeKey)) {
            continue;
        }
        const QKeySequence storedAlternative = QKeySequence::fromString(
            settings.value(alternativeKey).toString(),
            QKeySequence::PortableText);
#ifndef Q_OS_MACOS
        if (((version < 2 && binding.category == QStringLiteral("Global"))
             || (version < 3 && binding.category == QStringLiteral("Current panel"))) && storedAlternative.isEmpty()) {
            continue; // Older profiles saved an empty alternative for every action.
        }
#endif
#ifdef Q_OS_LINUX
        const bool legacyEscapeDefault =
            binding.command == ShortcutCommand::Escape
            && storedSequence == shortcut("J, K")
            && storedAlternative.isEmpty();
        if (!legacyEscapeDefault) {
            binding.alternative = storedAlternative;
        }
#else
        binding.alternative = storedAlternative;
#endif
    }
    settings.endGroup();
    return bindings;
}

void saveShortcutBindings(const QString& rootPath,
                          const QVector<ShortcutBinding>& bindings)
{
    QSettings settings(uiSettingsPath(rootPath), QSettings::IniFormat);
    settings.beginGroup(shortcutSettingsGroup());
    settings.setValue(QStringLiteral("defaults_version"), 3);
    for (const ShortcutBinding& binding : bindings) {
        settings.setValue(
            binding.id,
            binding.sequence.toString(QKeySequence::PortableText));
        settings.setValue(
            binding.id + QStringLiteral("_alternative"),
            binding.alternative.toString(QKeySequence::PortableText));
    }
    settings.endGroup();
}

QString shortcutPlatformName()
{
#ifdef Q_OS_WIN
    return QStringLiteral("Windows");
#elif defined(Q_OS_MACOS) || defined(Q_OS_MAC)
    return QStringLiteral("macOS");
#else
    return QStringLiteral("Linux");
#endif
}

QString shortcutPlatformDescription()
{
#ifdef Q_OS_WIN
    return QStringLiteral(
        "Windows defaults use arrow keys and Esc. You can optionally add one alternative shortcut per action.");
#elif defined(Q_OS_MACOS) || defined(Q_OS_MAC)
    return QStringLiteral(
        "By default, the arrow keys or H/J/K/L select a panel. Enter or I activates, and Esc or J then K cancels.");
#else
    return QStringLiteral(
        "Linux defaults use Vim-style H/J/K/L navigation, including in popup menus, and J, K as an Escape equivalent. You can optionally add one alternative shortcut per action.");
#endif
}

QString nativeShortcutText(const QKeySequence& sequence)
{
    const QString text = sequence.toString(QKeySequence::NativeText);
    return text.isEmpty() ? QStringLiteral("None") : text;
}
