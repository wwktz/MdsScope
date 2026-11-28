// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#include "workspace_window.hpp"
#include "core/font_settings.hpp"
#include "main_window/main_window.hpp"
#include "ssh/ssh_tunnel_manager.hpp"

#include <QApplication>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QStackedWidget>
#include <QStyle>
#include <QTabBar>
#include <QToolButton>
#include <QWindow>

#include <algorithm>
#include <utility>

namespace {
class WorkspaceTabBar final : public QTabBar {
public:
    using QTabBar::QTabBar;

    QSize minimumSizeHint() const override
    {
        const QSize minimum = QTabBar::minimumSizeHint();
        // Qt reserves room for scroll buttons even when there is only one short tab.
        return count() == 1 ? minimum.boundedTo(sizeHint()) : minimum;
    }

protected:
    QSize minimumTabSizeHint(int index) const override
    {
        // For short titles like "init", Qt's elided "in..." can be wider than the title.
        return QTabBar::minimumTabSizeHint(index).boundedTo(tabSizeHint(index));
    }
};

class TabButton final : public QToolButton {
public:
    enum Symbol { Add, Close };

    TabButton(Symbol symbol, QWidget* parent) : QToolButton(parent), symbol_(symbol)
    {
        const bool close = symbol == Close;
        const QString label = close ? WorkspaceWindow::tr("Close tab") : WorkspaceWindow::tr("New tab");
        setObjectName(close ? "tabClose" : "tabAdd");
        setAccessibleName(label);
        setToolTip(label);
        setAutoRaise(true);
        setFixedSize(24, 24);
        setAttribute(Qt::WA_LayoutUsesWidgetRect);
        if (close) setFocusPolicy(Qt::NoFocus);
    }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        QToolButton::paintEvent(event);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.translate(QRectF(rect()).center());
        // Scale the 24-unit glyph independently of its click target.
        const qreal pointDelta = QApplication::font().pointSizeF() - FontSettings{}.uiSize;
        const qreal iconExtent = std::clamp(18.0 + 0.5 * pointDelta, 14.0, 22.0);
        painter.scale(iconExtent / 24.0, iconExtent / 24.0);
        if (symbol_ == Close) painter.rotate(45);
        painter.setPen(QPen(palette().buttonText().color(), 1.8, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(QPointF(-7, 0), QPointF(7, 0));
        painter.drawLine(QPointF(0, -7), QPointF(0, 7));
    }

private:
    const Symbol symbol_;
};

QToolButton* titleButton(QWidget* parent, const QString& label)
{
    auto* button = new QToolButton(parent);
    button->setAccessibleName(label);
    button->setToolTip(label);
    button->setAutoRaise(true);
    return button;
}
}

WorkspaceWindow::WorkspaceWindow(QString rootPath, SshTunnelManager* tunnel)
    : rootPath_(std::move(rootPath)), header_(new QWidget(this)),
      headerLayout_(new QHBoxLayout(header_)), tabs_(new WorkspaceTabBar(header_)),
      pages_(new QStackedWidget(this)), tunnel_(tunnel ? tunnel : new SshTunnelManager(this))
{
    setWindowTitle(QStringLiteral("MdsScope"));
    setWindowIcon(QApplication::windowIcon());
#if defined(Q_OS_MACOS) || (defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 9, 0))
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    setWindowFlags(windowFlags() | Qt::ExpandedClientAreaHint | Qt::NoTitleBarBackgroundHint);
#endif
    setAttribute(Qt::WA_ContentsMarginsRespectsSafeArea, false);
#else
    // X11/Wayland decorations belong to the compositor. Use one client-side
    // title bar so the tabs, window controls and theme share the same row.
    setWindowFlag(Qt::FramelessWindowHint);
    customFrame_ = true;
#endif
    auto* root = new QVBoxLayout(this);
    root->setSpacing(0);
    header_->setObjectName("workspaceTitleBar");
    header_->installEventFilter(this);
    headerLayout_->setSpacing(3);
    tabs_->setObjectName("workspaceTabs");
    tabs_->setDocumentMode(true);
    tabs_->setDrawBase(false);
    tabs_->setTabsClosable(true);
    tabs_->setExpanding(false);
    tabs_->setElideMode(Qt::ElideRight);
    tabs_->setUsesScrollButtons(true);
    tabs_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    headerLayout_->addWidget(tabs_, 0, Qt::AlignVCenter);
    auto* add = new TabButton(TabButton::Add, header_);
    headerLayout_->addWidget(add, 0, Qt::AlignVCenter);
    headerLayout_->addStretch();
    if (customFrame_) {
        auto* minimize = titleButton(header_, tr("Minimize"));
        minimize->setIcon(style()->standardIcon(QStyle::SP_TitleBarMinButton));
        maximize_ = titleButton(header_, tr("Maximize"));
        auto* close = titleButton(header_, tr("Close window"));
        close->setIcon(style()->standardIcon(QStyle::SP_TitleBarCloseButton));
        for (auto* button : {minimize, maximize_, close}) {
            headerLayout_->addWidget(button);
        }
        connect(minimize, &QToolButton::clicked, this, &QWidget::showMinimized);
        connect(maximize_, &QToolButton::clicked, this, [this] {
            isMaximized() ? showNormal() : showMaximized();
        });
        connect(close, &QToolButton::clicked, this, &QWidget::close);
        setMouseTracking(true);
    }
    root->addWidget(header_);
    root->addWidget(pages_, 1);
    connect(add, &QToolButton::clicked, this, &WorkspaceWindow::addTab);
    connect(tabs_, &QTabBar::tabCloseRequested, this, &WorkspaceWindow::closeTab);
    connect(tabs_, &QTabBar::currentChanged, pages_, &QStackedWidget::setCurrentIndex);
    updateTitleBar();
    addTab();
}

void WorkspaceWindow::addTab()
{
    auto* page = new MainWindow(rootPath_, pages_, tunnel_);
    page->setWindowFlags(Qt::Widget);
    pages_->addWidget(page);
    const int newIndex = tabs_->addTab(QStringLiteral("init"));
    // Keep Qt's close-tab behavior, with one consistently positioned hit target.
    const auto nativeSide = static_cast<QTabBar::ButtonPosition>(
        tabs_->style()->styleHint(QStyle::SH_TabBar_CloseButtonPosition, nullptr, tabs_));
    if (auto* nativeClose = tabs_->tabButton(newIndex, nativeSide)) {
        tabs_->setTabButton(newIndex, nativeSide, nullptr);
        nativeClose->deleteLater();
    }
    auto* closeButton = new TabButton(TabButton::Close, tabs_);
#ifdef Q_OS_MACOS
    tabs_->setTabButton(newIndex, QTabBar::LeftSide, closeButton);
#else
    tabs_->setTabButton(newIndex, nativeSide, closeButton);
#endif
    connect(closeButton, &QToolButton::clicked, this, [this, page] { closeTab(pages_->indexOf(page)); });
    connect(page, &MainWindow::apiLoginChanged, this, [this, page] { emit apiLoginChanged(page); });
    connect(page, &MainWindow::tabCaptionChanged, this, [this, page](const QString& caption) {
        const int index = pages_->indexOf(page);
        if (index >= 0 && !caption.isEmpty()) {
            tabs_->setTabText(index, QString(caption).replace('&', "&&"));
            tabs_->setTabToolTip(index, caption);
        }
    });
    connect(page, &MainWindow::tabCommandRequested, this, [this, page](ShortcutCommand command) {
        if (page != pages_->currentWidget()) {
            return;
        }
        if (command == ShortcutCommand::NewTab) {
            addTab();
        } else if (command == ShortcutCommand::CloseTab) {
            closeTab(tabs_->currentIndex());
        } else if (command == ShortcutCommand::NewWindow) {
            emit newWindowRequested();
        } else if (command == ShortcutCommand::CloseWindow) {
            close();
        } else {
            const int index = static_cast<int>(command) - static_cast<int>(ShortcutCommand::Tab1);
            if (index >= 0 && index < tabs_->count()) {
                tabs_->setCurrentIndex(index);
            }
        }
    });
    connect(page, &MainWindow::shortcutBindingsChanged, this, [this](const auto& bindings) {
        applyShortcutBindings(bindings);
        emit shortcutsChanged(bindings);
    });
    tabs_->setCurrentIndex(newIndex);
}

void WorkspaceWindow::applyShortcutBindings(const QVector<ShortcutBinding>& bindings)
{
    for (int i = 0; i < pages_->count(); ++i) {
        qobject_cast<MainWindow*>(pages_->widget(i))->applyShortcutBindings(bindings);
    }
}

void WorkspaceWindow::closeTab(int index)
{
    if (auto* page = pages_->widget(index)) {
        // A keyboard close is dispatched by the page itself.
        pages_->removeWidget(page);
        tabs_->removeTab(index);
        if (tabs_->count()) {
            pages_->setCurrentIndex(tabs_->currentIndex());
        } else {
            close();
        }
        page->deleteLater();
    }
}

void WorkspaceWindow::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if (tabs_->count() == 0) {
        addTab(); // Reopening the last closed window starts a fresh init page.
    }
    updateTitleBar();
}

void WorkspaceWindow::updateTitleBar()
{
    const bool normal = !isMaximized() && !isFullScreen();
    const int edge = customFrame_ && normal ? 4 : 0;
    layout()->setContentsMargins(edge, edge, edge, edge);
    int left = 8;
    int right = 8;
    int height = 34;
    if (!isFullScreen()) {
#ifdef Q_OS_MACOS
        left = 88; // Standard close, minimize and zoom controls.
#elif defined(Q_OS_WIN)
        if (!customFrame_) {
            right = 152; // Three native caption buttons in logical pixels.
        }
#endif
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        if (!customFrame_ && windowHandle()) {
            const auto safe = windowHandle()->safeAreaMargins();
            left = qMax(left, safe.left());
            right = qMax(right, safe.right());
            height = qMax(height, safe.top());
        }
#endif
    }
    headerLayout_->setContentsMargins(left, 2, right, 2);
    header_->setMinimumHeight(height);
    if (maximize_) {
        maximize_->setIcon(style()->standardIcon(isMaximized() ? QStyle::SP_TitleBarNormalButton
                                                               : QStyle::SP_TitleBarMaxButton));
        const QString label = isMaximized() ? tr("Restore") : tr("Maximize");
        maximize_->setToolTip(label);
        maximize_->setAccessibleName(label);
    }
}

bool WorkspaceWindow::event(QEvent* event)
{
    const auto type = event->type();
    if ((type == QEvent::WindowStateChange || type == QEvent::StyleChange
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
                     || type == QEvent::SafeAreaMarginsChange
#endif
                     ) && layout()) {
        updateTitleBar();
    }
    return QWidget::event(event);
}

bool WorkspaceWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == header_ && windowHandle()) {
        if (event->type() == QEvent::MouseButtonDblClick
            && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
            isMaximized() ? showNormal() : showMaximized();
            return true;
        }
        if (event->type() == QEvent::MouseButtonPress
            && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
            return windowHandle()->startSystemMove();
        }
    }
    return QWidget::eventFilter(watched, event);
}

Qt::Edges WorkspaceWindow::resizeEdges(QPoint position) const
{
    Qt::Edges edges;
    if (customFrame_ && !isFullScreen() && !isMaximized()) {
        const int border = layout()->contentsMargins().left();
        if (position.x() < border) edges |= Qt::LeftEdge;
        if (position.x() >= width() - border) edges |= Qt::RightEdge;
        if (position.y() < border) edges |= Qt::TopEdge;
        if (position.y() >= height() - border) edges |= Qt::BottomEdge;
    }
    return edges;
}

void WorkspaceWindow::mousePressEvent(QMouseEvent* event)
{
    const auto edges = resizeEdges(event->position().toPoint());
    if (edges && event->button() == Qt::LeftButton && windowHandle()->startSystemResize(edges)) {
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void WorkspaceWindow::mouseMoveEvent(QMouseEvent* event)
{
    const auto edges = resizeEdges(event->position().toPoint());
    if (edges == (Qt::TopEdge | Qt::LeftEdge) || edges == (Qt::BottomEdge | Qt::RightEdge))
        setCursor(Qt::SizeFDiagCursor);
    else if (edges == (Qt::BottomEdge | Qt::LeftEdge) || edges == (Qt::TopEdge | Qt::RightEdge))
        setCursor(Qt::SizeBDiagCursor);
    else if (edges & (Qt::LeftEdge | Qt::RightEdge))
        setCursor(Qt::SizeHorCursor);
    else if (edges & (Qt::TopEdge | Qt::BottomEdge))
        setCursor(Qt::SizeVerCursor);
    else
        unsetCursor();
    QWidget::mouseMoveEvent(event);
}

WorkspaceWindows::WorkspaceWindows(QString rootPath, std::function<void(QWidget*)> configure)
    : rootPath_(std::move(rootPath)), configure_(std::move(configure)), tunnel_(new SshTunnelManager(this))
{
#ifdef Q_OS_MACOS
    QObject::connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive && !QApplication::activeModalWidget()
            && std::none_of(windows_.cbegin(), windows_.cend(), [](auto* w) { return w->isVisible(); })) {
            openWindow();
        }
    });
#endif
}

WorkspaceWindows::~WorkspaceWindows()
{
    while (!windows_.isEmpty()) {
        delete windows_.takeLast();
    }
}

WorkspaceWindow* WorkspaceWindows::openWindow()
{
    auto* window = new WorkspaceWindow(rootPath_, tunnel_);
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->resize(1440, 920);
    if (configure_) configure_(window);
    if (auto* current = QApplication::activeWindow(); windows_.contains(qobject_cast<WorkspaceWindow*>(current))) {
        window->move(current->pos() + QPoint(20, 20));
    }
    windows_.append(window);
    connect(window, &QObject::destroyed, this, [this, window] { windows_.removeAll(window); });
    connect(window, &WorkspaceWindow::apiLoginChanged, this, [this](MainWindow* source) {
        for (auto* workspace : std::as_const(windows_)) {
            for (auto* page : workspace->findChildren<MainWindow*>()) {
                if (page != source) page->refreshApiLogin();
            }
        }
    });
    connect(window, &WorkspaceWindow::newWindowRequested, this, [this] { openWindow(); });
    connect(window, &WorkspaceWindow::shortcutsChanged, this, [this, window](const auto& bindings) {
        for (auto* other : std::as_const(windows_)) {
            if (other != window) other->applyShortcutBindings(bindings);
        }
    });
    window->show();
    window->raise();
    window->activateWindow();
    return window;
}
