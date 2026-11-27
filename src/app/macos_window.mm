// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#include "platform_integration.hpp"

#import <AppKit/AppKit.h>

#include <QApplication>
#include <QScreen>
#include <QWidget>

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
    [file addItemWithTitle:@"Close Window" action:@selector(performClose:) keyEquivalent:@"w"];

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
        [view.window setFrameAutosaveName:@"MdsScopeMainWindow"];
    }

    // Qt's Cocoa plugin also emits ApplicationActive for a Dock reopen.
    QObject::connect(qApp, &QGuiApplication::applicationStateChanged, &window,
                     [&window](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive && !window.isVisible()
            && !QApplication::activeModalWidget()) {
            window.show();
            window.raise();
            window.activateWindow();
        }
    });
}
