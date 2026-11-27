// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QtGlobal>

class QWidget;

#ifdef Q_OS_MACOS
void installMacWindowMenu();
void configureMacMainWindow(QWidget& window);
#endif

void preparePlatformProcess();
void installPlatformApplicationIntegration();
void applyPlatformWindowIntegration(QWidget* window);
