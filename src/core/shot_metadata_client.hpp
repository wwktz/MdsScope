// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QHash>
#include <QString>

struct LatestShotResult {
    QString shot;
    bool signInRequired = false;
};

enum class SummaryStatus { Unavailable, SignInRequired, Ready };

struct ShotSummary {
    QString shot;
    QString ip;
    QString pulse;
    QString it;
    QString time;
    SummaryStatus status = SummaryStatus::Unavailable;
};

class ShotMetadataClient final {
public:
    static LatestShotResult latestShot(const QString& api, const QHash<QString, QString>& properties);
    static ShotSummary loadSummary(const QString& shot, const QString& api, const QHash<QString, QString>& properties);
};
