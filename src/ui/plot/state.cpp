// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/series_style.hpp"
#include "core/mds_helpers.hpp"
#include "helpers.hpp"
#include "plot_widget.hpp"

#include <QCursor>
#include <QSizePolicy>
#include <QTimer>

#include <utility>

PlotWidget::PlotWidget(QWidget* parent)
    : QWidget(parent)
{
    setMinimumSize(120, 60);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);
}

void PlotWidget::setFontSettings(FontSettings settings)
{
    fontSettings_ = std::move(settings);
    invalidatePlotCache();
    update();
}

void PlotWidget::setSpec(PlotSpec spec)
{
    // Multi-shot layouts can change individual signal shots as well as the panel shot.
    for (int i = 0; i < std::min(spec_.signalSpecs.size(), spec.signalSpecs.size()); ++i) {
        if (effectiveSignalShot(spec_, spec_.signalSpecs[i]) != effectiveSignalShot(spec, spec.signalSpecs[i])) {
            series_[i] = {};
        }
    }
    spec_ = std::move(spec);
    rebuildSeriesColorCache();
    rebuildLegendCache();
    series_.resize(spec_.signalSpecs.size());
    dataBoundsDirty_ = true;
    invalidatePlotCache();
    syncedPoint_ = {};
    hoverText_.clear();
    hoverSeriesIndex_ = -1;
    hoverSeriesLocked_ = false;
    pointTrackingActive_ = false;
    ++pointHoverGeneration_;
    pointHoverQueued_ = false;
    hasView_ = false;
    view_ = {};
    update();
}

void PlotWidget::setReadModes(const PlotSpec& spec)
{
    // Rate is fetch-only. Copy only the two rate fields so this no-redraw fast
    // path can never silently accept a title, legend, color, visibility, shot,
    // range, or source change that does require rebuilding display state.
    Q_ASSERT(spec_.signalSpecs.size() == spec.signalSpecs.size());
    if (spec_.signalSpecs.size() != spec.signalSpecs.size()) {
        return;
    }
    for (int i = 0; i < spec_.signalSpecs.size(); ++i) {
        spec_.signalSpecs[i].readMode = spec.signalSpecs[i].readMode;
        spec_.signalSpecs[i].readModeExplicit =
            spec.signalSpecs[i].readModeExplicit;
    }
}

void PlotWidget::setShot(QString shot)
{
    if (spec_.shot == shot) {
        return;
    }
    for (int i = 0; i < spec_.signalSpecs.size(); ++i) {
        if (spec_.signalSpecs[i].shot.trimmed().isEmpty()) {
            setSeries(i, {});
        }
    }
    clearSyncedPoint();
    spec_.shot = std::move(shot);
    // The effective shot is part of every non-overridden legend label. Keep
    // the fast shot-change path, but refresh the cached text and both rendered
    // panel sizes so they cannot continue showing the previous shot number.
    rebuildLegendCache();
    invalidateBaseCaches();
    update();
}

bool PlotWidget::hasSeriesData(int index) const
{
    return index >= 0 && index < series_.size() && series_[index].hasData();
}

QVector<SignalSeries> PlotWidget::seriesSnapshot() const
{
    return series_;
}

void PlotWidget::setSeries(int index, SignalSeries series)
{
    if (index >= series_.size()) {
        series_.resize(index + 1);
    }
    const int pointCount = series.pointCount();
    const int expectedBlocks = (pointCount + kMinMaxBlockSize - 1) / kMinMaxBlockSize;
    const bool indexValid = pointCount < kMinMaxBlockSize * 4
                            ? series.minMaxBlockSize == 0
                            : series.minMaxBlockSize == kMinMaxBlockSize
                                  && series.minYBlocks.size() == expectedBlocks
                                  && series.maxYBlocks.size() == expectedBlocks;
    if (!indexValid) {
        rebuildMinMaxIndex(series);
    }
    series_[index] = std::move(series);
    dataBoundsDirty_ = true;
    invalidatePlotCache();
    scheduleUpdate();
}

void PlotWidget::clearSeries()
{
    for (auto& s : series_) {
        s = {};
    }
    dataBoundsDirty_ = true;
    invalidatePlotCache();
    clearSyncedPoint();
    hasView_ = false;
    hoverText_.clear();
    hoverSeriesIndex_ = -1;
    hoverSeriesLocked_ = false;
    pointTrackingActive_ = false;
    ++pointHoverGeneration_;
    pointHoverQueued_ = false;
    scheduleUpdate();
}

void PlotWidget::clearSeriesPreservingView()
{
    // Preserve exactly what was last displayed without forcing dataBounds() to
    // rescan a dirty Full dataset on the UI thread. If the plot has never been
    // rendered, there is no visible axis that needs preserving.
    const QRectF preservedView =
        hasView_ && view_.isValid() ? view_ : cachedDataBounds_;
    clearSeries();
    if (!preservedView.isValid()
        || preservedView.width() <= 0.0
        || preservedView.height() <= 0.0) {
        return;
    }
    view_ = preservedView;
    hasView_ = true;
    invalidatePlotCache();
}

void PlotWidget::scheduleUpdate()
{
    if (!isVisible()) {
        return;
    }
    if (updateQueued_) {
        return;
    }
    updateQueued_ = true;
    QTimer::singleShot(16, this, [this] {
        updateQueued_ = false;
        update();
    });
}

void PlotWidget::schedulePointHoverUpdate(const QPointF& pixelPos)
{
    pendingPointHoverPos_ = pixelPos;
    if (pointHoverQueued_) {
        return;
    }
    pointHoverQueued_ = true;
    const int generation = pointHoverGeneration_;
    QTimer::singleShot(16, this, [this, generation] {
        if (generation != pointHoverGeneration_) {
            return;
        }
        pointHoverQueued_ = false;
        if (interactionMode_ != InteractionMode::Point || !pointTrackingActive_ || !hoverSeriesLocked_) {
            return;
        }
        const bool changed = updateHover(pendingPointHoverPos_);
        if (changed && !hoverText_.isEmpty()) {
            emit pointXChanged(hoverData_.x());
        }
    });
}

void PlotWidget::deactivatePointTracking()
{
    pointTrackingActive_ = false;
    ++pointHoverGeneration_;
    pointHoverQueued_ = false;
    hoverText_.clear();
    hoverSeriesIndex_ = -1;
    hoverSeriesLocked_ = false;
}

bool PlotWidget::pausePointTracking()
{
    if (!pointTrackingActive_) {
        return false;
    }
    pointTrackingActive_ = false;
    ++pointHoverGeneration_;
    pointHoverQueued_ = false;
    update();
    emit pointTrackingPaused();
    return true;
}

bool PlotWidget::resumePointTracking()
{
    if (interactionMode_ != InteractionMode::Point
        || pointTrackingActive_
        || hoverText_.isEmpty()
        || hoverSeriesIndex_ < 0
        || !hoverSeriesLocked_) {
        return false;
    }
    pointTrackingActive_ = true;
    emit pointXChanged(hoverData_.x());
    update();
    return true;
}

void PlotWidget::moveCursorToActivePoint() const
{
    if (!isVisible() || !pointTrackingActive_ || hoverText_.isEmpty()
        || !plotRect().contains(hoverPixel_)) {
        return;
    }
    QCursor::setPos(mapToGlobal(hoverPixel_.toPoint()));
}

void PlotWidget::setSelected(bool selected)
{
    if (selected_ == selected) {
        return;
    }
    selected_ = selected;
    const QRect dirty = selectionBorderDirtyRect();
    if (dirty.isValid() && !dirty.isEmpty()) {
        update(dirty);
    }
}

void PlotWidget::setLargeDisplayMode(bool enabled)
{
    if (largeDisplayMode_ == enabled) {
        return;
    }
    largeDisplayMode_ = enabled;
    // Each display mode owns its base render. Data/view/style changes dirty
    // both through invalidatePlotCache(); changing only the mode may therefore
    // reuse a previously rendered frame at the matching size.
    polylineCacheDirty_ = true;
    update();
}

bool PlotWidget::deferRegularCacheRefresh()
{
    regularCacheRefreshDeferred_ = !regularBaseCache_.isNull()
                                   && regularBaseCacheSize_.isValid();
    return regularCacheRefreshDeferred_;
}

void PlotWidget::resumeDeferredRegularCacheRefresh()
{
    if (!regularCacheRefreshDeferred_) {
        return;
    }
    regularCacheRefreshDeferred_ = false;
    if (!largeDisplayMode_ && regularBaseCacheDirty_ && isVisible()) {
        repaint();
    }
}

void PlotWidget::cancelDeferredRegularCacheRefresh()
{
    regularCacheRefreshDeferred_ = false;
}

void PlotWidget::refreshStyle()
{
    invalidatePlotCache();
    update();
}

void PlotWidget::setInteractionMode(InteractionMode mode)
{
    if (interactionMode_ == mode && !dragging_ && !zooming_) {
        return;
    }
    const QRect oldZoomDirty = zoomRubberBandDirtyRect(zoomRubberBand_);
    interactionMode_ = mode;
    dragging_ = false;
    zooming_ = false;
    zoomRubberBand_ = {};
    if (interactionMode_ != InteractionMode::Point) {
        hoverText_.clear();
        hoverSeriesIndex_ = -1;
        hoverSeriesLocked_ = false;
        pointTrackingActive_ = false;
        ++pointHoverGeneration_;
        pointHoverQueued_ = false;
        clearSyncedPoint();
    }
    if (oldZoomDirty.isValid() && !oldZoomDirty.isEmpty()) {
        update(oldZoomDirty);
    }
}

QRectF PlotWidget::currentView() const
{
    return effectiveView();
}

QColor PlotWidget::seriesColor(int index) const
{
    if (index >= 0 && index < seriesColors_.size()) {
        return seriesColors_[index];
    }
    return QColor(colorForIndex(index));
}

void PlotWidget::rebuildSeriesColorCache()
{
    seriesColors_.clear();
    seriesColors_.reserve(spec_.signalSpecs.size());
    for (int i = 0; i < spec_.signalSpecs.size(); ++i) {
        const QString colorName = spec_.signalSpecs[i].colorName;
        const QColor color(colorName.isEmpty() ? colorForIndex(i) : colorName);
        seriesColors_.push_back(color.isValid() ? color : QColor(colorForIndex(i)));
    }
}

void PlotWidget::rebuildLegendCache()
{
    legendLabels_.clear();
    legendSeriesIndexes_.clear();
    legendLabels_.reserve(spec_.signalSpecs.size());
    legendSeriesIndexes_.reserve(spec_.signalSpecs.size());
    for (int i = 0; i < spec_.signalSpecs.size(); ++i) {
        const SignalSpec& sig = spec_.signalSpecs[i];
        if (sig.hidden) {
            continue;
        }
        QString label = normalizedMdsSignal(sig.yExpr);
        if (label.startsWith('\\')) {
            label.remove(0, 1);
        }
        const QString shot = effectiveSignalShot(spec_, sig);
        if (!shot.isEmpty()) {
            label += " " + shot;
        }
        if (label.isEmpty()) {
            continue;
        }
        legendLabels_.push_back(label);
        legendSeriesIndexes_.push_back(i);
    }
}

void PlotWidget::invalidateBaseCaches()
{
    regularBaseCacheDirty_ = true;
    largeBaseCacheDirty_ = true;
}

void PlotWidget::invalidatePlotCache()
{
    invalidateBaseCaches();
    polylineCacheDirty_ = true;
}
