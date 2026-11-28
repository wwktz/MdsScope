// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ui/main_window/shortcut_settings.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QHash>
#include <QSettings>
#include <QTemporaryDir>

#include <algorithm>
#include <utility>

QString uiSettingsPath(const QString& rootPath)
{
    return QDir(rootPath).filePath(QStringLiteral("ui.ini"));
}

namespace {
const ShortcutBinding* bindingFor(
    const QVector<ShortcutBinding>& bindings,
    ShortcutCommand command)
{
    const auto it = std::find_if(
        bindings.cbegin(),
        bindings.cend(),
        [command](const ShortcutBinding& binding) {
            return binding.command == command;
        });
    return it == bindings.cend() ? nullptr : &*it;
}

bool expect(bool condition, const char* message)
{
    if (!condition) {
        qCritical("%s", message);
    }
    return condition;
}
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QVector<ShortcutBinding> bindings =
        defaultShortcutBindings();
    bool ok = true;
    ok &= expect(bindings.size() == 50,
                 "unexpected shortcut count");
    const QHash<QString, QString> expectedAlternatives{
#ifdef Q_OS_MACOS
        {"menu_activate", "I"}, {"exit_point", "J, K"},
        {"panel_left", "H"}, {"panel_down", "J"}, {"panel_up", "K"}, {"panel_right", "L"},
        {"point_previous", "H"}, {"point_next", "L"},
#elif defined(Q_OS_LINUX)
        {"exit_point", "Esc"},
#endif
    };
    for (const ShortcutBinding& binding : std::as_const(bindings)) {
        ok &= expect(!binding.sequence.isEmpty(),
                     "default shortcut is empty");
        QString expectedAlternative = expectedAlternatives.value(binding.id);
#ifndef Q_OS_MACOS
        if (binding.category == "Global" || binding.category == "Tabs" || binding.category == "Current panel") {
            expectedAlternative = binding.sequence.toString(QKeySequence::PortableText);
#ifdef Q_OS_LINUX
            expectedAlternative.replace("Meta+", binding.category == "Current panel" ? "Alt+" : "Ctrl+");
#else
            expectedAlternative.replace("Meta+", "Ctrl+");
#endif
        }
#endif
        ok &= expect(binding.alternative.toString(QKeySequence::PortableText)
                         == expectedAlternative,
                     "unexpected default alternative shortcut");
    }

    const ShortcutBinding* panelLeft =
        bindingFor(bindings, ShortcutCommand::PanelLeft);
    const ShortcutBinding* exitPoint =
        bindingFor(bindings, ShortcutCommand::Escape);
    const ShortcutBinding* previousShot =
        bindingFor(bindings, ShortcutCommand::PreviousShot);
    const ShortcutBinding* pointPrevious =
        bindingFor(bindings, ShortcutCommand::PointPrevious);
    const ShortcutBinding* menuActivate =
        bindingFor(bindings, ShortcutCommand::MenuActivate);
    const ShortcutBinding* globalRate =
        bindingFor(bindings, ShortcutCommand::GlobalRate);
    const ShortcutBinding* panelRate =
        bindingFor(bindings, ShortcutCommand::PanelRate);
    const ShortcutBinding* menuDown =
        bindingFor(bindings, ShortcutCommand::MenuDown);
    const ShortcutBinding* refreshData =
        bindingFor(bindings, ShortcutCommand::RefreshData);
    const ShortcutBinding* resetAll =
        bindingFor(bindings, ShortcutCommand::ResetAllScales);
    const ShortcutBinding* resetCurrent =
        bindingFor(bindings, ShortcutCommand::ResetCurrentScale);
    ok &= expect(panelLeft && exitPoint && previousShot
                     && pointPrevious && menuActivate
                     && globalRate && panelRate
                     && menuDown && refreshData && resetAll
                     && resetCurrent,
                 "missing platform shortcut");
    ok &= expect(
        menuActivate->sequence.toString(QKeySequence::PortableText)
            == QStringLiteral("Enter"),
        "Enter / Activate should default to Enter");
    ok &= expect(
        resetCurrent->sequence.toString(QKeySequence::PortableText)
            == QStringLiteral("Ctrl+R, C"),
        "Reset Current should default to Ctrl+R, C");
#ifdef Q_OS_MACOS
    const QString expectedRefresh = QStringLiteral("Ctrl+G, F");
#else
    const QString expectedRefresh = QStringLiteral("Meta+G, F");
#endif
    ok &= expect(refreshData->sequence.toString(QKeySequence::PortableText) == expectedRefresh,
                 "unexpected default refresh shortcut");
    ok &= expect(
        resetAll->sequence.toString(QKeySequence::PortableText)
            == QStringLiteral("Ctrl+R, A"),
        "Reset All should default to Ctrl+R, A");
    ok &= expect(
        globalRate->sequence.toString(QKeySequence::PortableText)
            == QString(expectedRefresh).replace(", F", ", R"),
        "global Rate shortcut should use the global prefix");
    ok &= expect(
        panelRate->sequence.toString(QKeySequence::PortableText)
            == QString(expectedRefresh).replace("G, F", "L, R"),
        "panel Rate shortcut should use the current-panel prefix");
#ifdef Q_OS_LINUX
    ok &= expect(
        menuDown->sequence.toString(QKeySequence::PortableText)
            == QStringLiteral("J"),
        "Linux should default to J popup-menu navigation");
    ok &= expect(
        panelLeft->sequence.toString(QKeySequence::PortableText)
            == QStringLiteral("H"),
        "Linux should default to H panel navigation");
    ok &= expect(
        exitPoint->sequence.toString(QKeySequence::PortableText)
            == QStringLiteral("J, K"),
        "Linux should default to J, K Escape");
    ok &= expect(
        previousShot->sequence.toString(QKeySequence::PortableText)
            == QStringLiteral("Ctrl+H"),
        "Linux should default to Ctrl+H previous shot");
    ok &= expect(
        pointPrevious->sequence.toString(QKeySequence::PortableText)
            == QStringLiteral("H"),
        "Linux should default to H Point movement");
#else
    ok &= expect(
        panelLeft->sequence.toString(QKeySequence::PortableText)
            == QStringLiteral("Left"),
        "non-Linux platforms should default to arrow navigation");
    ok &= expect(
        exitPoint->sequence.toString(QKeySequence::PortableText)
            == QStringLiteral("Esc"),
        "non-Linux platforms should default to Esc Point exit");
    ok &= expect(
        pointPrevious->sequence.toString(QKeySequence::PortableText)
            == QStringLiteral("Left"),
        "non-Linux platforms should default to arrow Point movement");
#endif

    QTemporaryDir temporary;
    ok &= expect(temporary.isValid(),
                 "could not create temporary settings directory");
    if (temporary.isValid()) {
        bindings[0].alternative =
            QKeySequence::fromString(
                QStringLiteral("Ctrl+Shift+S"),
                QKeySequence::PortableText);
        auto menuActivateIt = std::find_if(
            bindings.begin(),
            bindings.end(),
            [](const ShortcutBinding& binding) {
                return binding.command
                       == ShortcutCommand::MenuActivate;
            });
        if (menuActivateIt != bindings.end()) {
            menuActivateIt->alternative =
                QKeySequence::fromString(
                    QStringLiteral("A"),
                    QKeySequence::PortableText);
        }
        saveShortcutBindings(temporary.path(), bindings);
        const QVector<ShortcutBinding> loaded =
            loadShortcutBindings(temporary.path());
        ok &= expect(
            loaded[0].alternative == bindings[0].alternative,
            "alternative shortcut did not persist");
        const ShortcutBinding* loadedMenuActivate =
            bindingFor(loaded, ShortcutCommand::MenuActivate);
        ok &= expect(
            loadedMenuActivate
                && loadedMenuActivate->alternative.toString(
                       QKeySequence::PortableText)
                       == QStringLiteral("A"),
            "custom Enter / Activate alternative did not persist");
    }

#ifdef Q_OS_MACOS
    QTemporaryDir macConfig;
    if (!macConfig.isValid()) {
        return 1;
    }
    QSettings settings(uiSettingsPath(macConfig.path()), QSettings::IniFormat);
    settings.beginGroup(QStringLiteral("shortcuts/macos"));
    settings.setValue("open_web_menu_alternative", "Alt+U");
    settings.setValue("focus_shot", "I");
    settings.setValue("refresh_data", "Ctrl+Shift+R");
    settings.setValue("maximize_panel", "Meta+M");
    for (const auto& oldWeb : {QStringLiteral("Ctrl+W"), QStringLiteral("Meta+W")}) {
        settings.setValue("open_web_menu", oldWeb);
        settings.sync();
        const auto migrated = loadShortcutBindings(macConfig.path());
        for (const auto& binding : migrated) {
            if (binding.command == ShortcutCommand::OpenWebMenu) {
                ok &= expect(binding.category == "Global" && binding.sequence == QKeySequence("Ctrl+G, W")
                                 && binding.alternative == QKeySequence("Alt+U"),
                             "web shortcut migration lost the global chord or custom alternative");
            } else if (binding.command == ShortcutCommand::FocusShot) {
                ok &= expect(binding.category == "Global" && binding.sequence == QKeySequence("Ctrl+G, I"),
                             "shot focus should migrate to the global group and chord");
            } else if (binding.command == ShortcutCommand::RefreshData) {
                ok &= expect(binding.category == "Global" && binding.sequence == QKeySequence("Ctrl+G, F"),
                             "refresh should migrate to the global group and chord");
            } else if (binding.command == ShortcutCommand::MaximizePanel) {
                ok &= expect(binding.sequence == QKeySequence("Ctrl+F"),
                             "maximize panel should migrate to Command-F");
            }
        }
    }
    settings.setValue("open_web_menu", "Alt+W");
    settings.setValue("panel_left", "Left");
    settings.setValue("panel_left_alternative", "");
    settings.sync();
    auto custom = loadShortcutBindings(macConfig.path());
    ok &= expect(bindingFor(custom, ShortcutCommand::OpenWebMenu)->sequence == QKeySequence("Alt+W")
                     && bindingFor(custom, ShortcutCommand::PanelLeft)->alternative.isEmpty(),
                 "migration overwrote an assigned shortcut or a cleared alternative");
    for (auto& binding : custom) {
        if (binding.command == ShortcutCommand::MaximizePanel) {
            binding.sequence = QKeySequence("Meta+M");
        }
    }
    saveShortcutBindings(macConfig.path(), custom);
    const auto saved = loadShortcutBindings(macConfig.path());
    ok &= expect(bindingFor(saved, ShortcutCommand::MaximizePanel)->sequence == QKeySequence("Meta+M"),
                 "a deliberately reassigned former shortcut should survive a restart");
#endif

    QTemporaryDir legacyTemporary;
    ok &= expect(legacyTemporary.isValid(),
                 "could not create legacy settings directory");
    if (legacyTemporary.isValid()) {
        QVector<ShortcutBinding> legacy =
            defaultShortcutBindings();
        legacy.erase(
            std::remove_if(
                legacy.begin(),
                legacy.end(),
                [](const ShortcutBinding& binding) {
                    return binding.command
                           == ShortcutCommand::RefreshData;
                }),
            legacy.end());
        const auto legacyReset = std::find_if(
            legacy.begin(),
            legacy.end(),
            [](const ShortcutBinding& binding) {
                return binding.command
                       == ShortcutCommand::ResetAllScales;
            });
        if (legacyReset != legacy.end()) {
            legacyReset->sequence = QKeySequence::fromString(
                QStringLiteral("Ctrl+Shift+R"),
                QKeySequence::PortableText);
        }
        const auto legacyResetCurrent = std::find_if(
            legacy.begin(),
            legacy.end(),
            [](const ShortcutBinding& binding) {
                return binding.command
                       == ShortcutCommand::ResetCurrentScale;
            });
        if (legacyResetCurrent != legacy.end()) {
            legacyResetCurrent->sequence = QKeySequence::fromString(
                QStringLiteral("Ctrl+R"),
                QKeySequence::PortableText);
        }
        saveShortcutBindings(legacyTemporary.path(), legacy);
        const QVector<ShortcutBinding> migrated =
            loadShortcutBindings(legacyTemporary.path());
        const ShortcutBinding* migratedReset =
            bindingFor(migrated, ShortcutCommand::ResetAllScales);
        const ShortcutBinding* migratedRefresh =
            bindingFor(migrated, ShortcutCommand::RefreshData);
        const ShortcutBinding* migratedResetCurrent =
            bindingFor(migrated, ShortcutCommand::ResetCurrentScale);
        ok &= expect(
            migratedReset && migratedRefresh
                && migratedResetCurrent
                && migratedReset->sequence.toString(
                       QKeySequence::PortableText)
                       == QStringLiteral("Ctrl+R, A")
                && migratedRefresh->sequence.toString(QKeySequence::PortableText) == expectedRefresh
                && migratedResetCurrent->sequence.toString(
                       QKeySequence::PortableText)
                       == QStringLiteral("Ctrl+R, C"),
            "legacy Reset defaults were not migrated");
    }

    QTemporaryDir recentTemporary;
    ok &= expect(recentTemporary.isValid(),
                 "could not create recent settings directory");
    if (recentTemporary.isValid()) {
        QVector<ShortcutBinding> recent =
            defaultShortcutBindings();
        const auto recentReset = std::find_if(
            recent.begin(),
            recent.end(),
            [](const ShortcutBinding& binding) {
                return binding.command
                       == ShortcutCommand::ResetAllScales;
            });
        if (recentReset != recent.end()) {
            recentReset->sequence = QKeySequence::fromString(
                QStringLiteral("Ctrl+A, R"),
                QKeySequence::PortableText);
        }
        saveShortcutBindings(recentTemporary.path(), recent);
        const QVector<ShortcutBinding> migrated =
            loadShortcutBindings(recentTemporary.path());
        const ShortcutBinding* migratedReset =
            bindingFor(migrated, ShortcutCommand::ResetAllScales);
        ok &= expect(
            migratedReset
                && migratedReset->sequence.toString(
                       QKeySequence::PortableText)
                       == QStringLiteral("Ctrl+R, A"),
            "recent Reset All default was not migrated");
    }
    return ok ? 0 : 1;
}
