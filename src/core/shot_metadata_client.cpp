// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#include "shot_metadata_client.hpp"

#include "api_auth.hpp"

#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

namespace {
bool requiresLogin(int code)
{
    // EAST returns HTTP 200 with application code 21000 for an expired token.
    return code == 21000 || code == 401 || code == 403;
}
}

LatestShotResult ShotMetadataClient::latestShot(const QString& api, const QHash<QString, QString>& properties)
{
    const QString token = properties.value(QStringLiteral("Token"));
    const QString prefix =
        properties.value(QStringLiteral("Authorization_Prefix"),
                         properties.value(QStringLiteral("Init_Prefix"),
                                          QStringLiteral("Bearer")));
    const QString charset =
        properties.value(QStringLiteral("Charset"), QStringLiteral("UTF-8"));
    if (token.isEmpty()) {
        return {{}, true};
    }
    if (api.isEmpty()) {
        return {};
    }

    QNetworkAccessManager manager;
    QNetworkRequest request(QUrl(api + QStringLiteral("/treeShot")));
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      QStringLiteral("application/json; charset=") + charset);
    request.setRawHeader("Authorization", (prefix + ' ' + token).toUtf8());
    request.setRawHeader("User-Agent", "MdsScope/0.1");
    request.setTransferTimeout(4000);

    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QNetworkReply* reply = manager.post(request, QByteArray("{}"));
    QObject::connect(reply, &QNetworkReply::finished,
                     &loop, &QEventLoop::quit);
    QObject::connect(&timer, &QTimer::timeout,
                     &loop, &QEventLoop::quit);
    timer.start(4000);
    loop.exec();

    if (!timer.isActive()) {
        reply->abort();
        reply->deleteLater();
        return {};
    }

    const QByteArray body = reply->readAll();
    const auto error = reply->error();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    reply->deleteLater();
    if (status == 401 || status == 403) {
        return {{}, true};
    }
    if (error != QNetworkReply::NoError || body.isEmpty()) {
        return {};
    }

    const QJsonObject object = QJsonDocument::fromJson(body).object();
    const int code = object.value(QStringLiteral("code")).toVariant().toInt();
    if (requiresLogin(code)) {
        return {{}, true};
    }
    if (code != 20000) {
        return {};
    }
    // WebScope reads the scalar data field from a successful /treeShot reply.
    const QJsonValue data = object.value(QStringLiteral("data"));
    const int shot = data.isString() ? data.toString().trimmed().toInt() : data.toInt();
    return {shot > 0 ? QString::number(shot) : QString()};
}

ShotSummary ShotMetadataClient::loadSummary(const QString& shot, const QString& api,
                                           const QHash<QString, QString>& properties)
{
    ShotSummary summary;
    summary.shot = shot;
    const QString token = properties.value(QStringLiteral("Token"));
    const QString prefix =
        properties.value(QStringLiteral("Authorization_Prefix"),
                         properties.value(QStringLiteral("Init_Prefix"),
                                          QStringLiteral("Bearer")));
    const QString charset =
        properties.value(QStringLiteral("Charset"), QStringLiteral("UTF-8"));
    bool shotOk = false;
    const int shotNumber = shot.toInt(&shotOk);
    if (!shotOk || shotNumber <= 0 || api.isEmpty()) {
        return summary;
    }
    if (token.isEmpty()) {
        summary.status = SummaryStatus::SignInRequired;
        return summary;
    }

    QNetworkAccessManager manager;
    QNetworkRequest request(QUrl(api + QStringLiteral("/pcsEastTree")));
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      QStringLiteral("application/json; charset=") + charset);
    request.setRawHeader("Authorization", (prefix + ' ' + token).toUtf8());
    request.setRawHeader("User-Agent", "MdsScope/0.1");
    request.setTransferTimeout(2500);

    QJsonObject payload;
    payload.insert(QStringLiteral("treeshot"), shotNumber);

    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QNetworkReply* reply =
        manager.post(request,
                     QJsonDocument(payload)
                         .toJson(QJsonDocument::Compact));
    QObject::connect(reply, &QNetworkReply::finished,
                     &loop, &QEventLoop::quit);
    QObject::connect(&timer, &QTimer::timeout,
                     &loop, &QEventLoop::quit);
    timer.start(2500);
    loop.exec();

    if (!timer.isActive()) {
        reply->abort();
        reply->deleteLater();
        return summary;
    }

    const QByteArray body = reply->readAll();
    const auto error = reply->error();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    reply->deleteLater();
    const QJsonObject root = QJsonDocument::fromJson(body).object();
    const int code = root.value(QStringLiteral("code")).toVariant().toInt();
    if (status == 401 || status == 403 || requiresLogin(code)) {
        summary.status = SummaryStatus::SignInRequired;
        return summary;
    }
    if (error != QNetworkReply::NoError || code != 20000) {
        return summary;
    }
    const QJsonObject data = root.value(QStringLiteral("data")).toObject();
    const auto scalarText = [](const QJsonValue& value) {
        if (value.isString()) {
            return value.toString().trimmed();
        }
        if (value.isDouble()) {
            return QString::number(value.toDouble(), 'g', 8);
        }
        if (value.isBool()) {
            return value.toBool() ? QStringLiteral("true")
                                  : QStringLiteral("false");
        }
        return QString();
    };

    summary.ip = scalarText(data.value(QStringLiteral("pcrl01")));
    summary.pulse = scalarText(data.value(QStringLiteral("shot_len")));
    summary.it = scalarText(data.value(QStringLiteral("iv")));
    summary.time = scalarText(data.value(QStringLiteral("curr_time")));
    if (!summary.ip.isEmpty() || !summary.pulse.isEmpty() || !summary.it.isEmpty() || !summary.time.isEmpty()) {
        summary.status = SummaryStatus::Ready;
    }
    return summary;
}
