// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#include "platform_integration.hpp"

#import <AppKit/AppKit.h>

#include <QApplication>
#include <QKeySequenceEdit>
#include <QScreen>
#include <QSettings>
#include <QWindow>
#include <QWidget>

// Let a configurable Qt shortcut own Close Tab in the workspace, while
// standard macOS dialogs keep their native Command-W behavior.
@interface MdsCloseWindowItem : NSMenuItem
@end
@implementation MdsCloseWindowItem
- (NSString*)keyEquivalent
{
    if (!QApplication::activeModalWidget()) {
        return @"";
    }
    for (QWidget* focus = QApplication::focusWidget(); focus; focus = focus->parentWidget()) {
        if (qobject_cast<QKeySequenceEdit*>(focus)) {
            return @"";
        }
    }
    return @"w";
}
@end

namespace {
NSMenu* addMenu(NSMenu* menuBar, NSString* title)
{
    NSMenu* menu = [[[NSMenu alloc] initWithTitle:title] autorelease];
    NSMenuItem* item = [menuBar addItemWithTitle:title action:nil keyEquivalent:@""];
    item.submenu = menu;
    return menu;
}
}

void installMacWindowMenu()
{
    NSMenu* nativeBar = NSApp.mainMenu;
    if (!nativeBar) {
        return;
    }

    // AppKit routes these actions to the front window, including modal dialogs.
    NSMenu* file = addMenu(nativeBar, @"File");
    [file addItem:[[[MdsCloseWindowItem alloc] initWithTitle:@"Close Window"
                                                      action:@selector(performClose:) keyEquivalent:@""] autorelease]];

    NSMenu* view = addMenu(nativeBar, @"View");
    NSMenuItem* fullScreen = [view addItemWithTitle:@"Enter Full Screen"
                                             action:@selector(toggleFullScreen:)
                                      keyEquivalent:@"f"];
    fullScreen.keyEquivalentModifierMask = NSEventModifierFlagControl | NSEventModifierFlagCommand;

    NSMenu* window = addMenu(nativeBar, @"Window");
    [window addItemWithTitle:@"Minimize" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
    [window addItemWithTitle:@"Zoom" action:@selector(performZoom:) keyEquivalent:@""];
    NSApp.windowsMenu = window;
}

void configureMacMainWindow(QWidget& window)
{
    QApplication::setQuitOnLastWindowClosed(false);
    if (QScreen* screen = window.screen()) {
        window.resize(window.size().boundedTo(screen->availableSize() * 0.9));
    }
    if (QGuiApplication::platformName() == QStringLiteral("cocoa")) {
        NSView* view = reinterpret_cast<NSView*>(window.winId());
        view.window.titleVisibility = NSWindowTitleHidden;
        view.window.titlebarAppearsTransparent = YES;
#if QT_VERSION < QT_VERSION_CHECK(6, 9, 0)
        view.window.styleMask |= NSWindowStyleMaskFullSizeContentView;
#endif
        // AppKit frame autosave subtracts the title bar on each restore of a
        // full-size Qt content view. Read the previous native frame once and
        // then persist Qt's geometry, including maximized / fullscreen state.
        const QString geometryKey = QStringLiteral("ui/workspaceGeometry");
        if (!window.restoreGeometry(QSettings().value(geometryKey).toByteArray())) {
            [view.window setFrameUsingName:@"MdsScopeMainWindow"];
        }
        auto saveGeometry = [&window, geometryKey] {
            QSettings().setValue(geometryKey, window.saveGeometry());
        };
        QObject::connect(window.windowHandle(), &QWindow::visibleChanged, &window,
                         [saveGeometry](bool visible) { if (!visible) saveGeometry(); });
        QObject::connect(qApp, &QCoreApplication::aboutToQuit, &window, saveGeometry);
    }

}
