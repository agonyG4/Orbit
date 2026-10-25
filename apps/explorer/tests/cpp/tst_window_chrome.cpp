#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QtTest>
#include <memory>

class WindowChromeTest final : public QObject
{
    Q_OBJECT
private slots:
    void controlsChangeRealWindowState();
    void maximizeKeepsKeyboardFocus();
    void sharedControlsUseCompactThemeArtwork();
    void resizeRegionsFollowWindowState();
};

void WindowChromeTest::controlsChangeRealWindowState()
{
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(
        QStringLiteral(ASTREA_SHARED_QML_ROOT "/WindowControls.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto *controls = qobject_cast<QQuickItem *>(object.get());
    QVERIFY(controls);
    QQuickWindow window;
    window.resize(300, 100);
    controls->setParentItem(window.contentItem());
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    const auto click = [&](const char *name) {
        QQuickItem *button = nullptr;
        for (auto *item : controls->childItems()) {
            if (item->objectName() == QString::fromLatin1(name))
                button = item;
        }
        if (!button)
            return false;
        const QPoint point = button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint();
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, point);
        return true;
    };
    QVERIFY(click("maximizeWindowButton"));
    QTRY_COMPARE(window.visibility(), QWindow::Maximized);
    QVERIFY(click("maximizeWindowButton"));
    QTRY_COMPARE(window.visibility(), QWindow::Windowed);
    QVERIFY(click("minimizeWindowButton"));
    QTRY_COMPARE(window.visibility(), QWindow::Minimized);
    window.showNormal();
    QTRY_COMPARE(window.visibility(), QWindow::Windowed);
    QVERIFY(click("closeWindowButton"));
    QTRY_VERIFY(!window.isVisible());
}

void WindowChromeTest::maximizeKeepsKeyboardFocus()
{
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(
        QStringLiteral(ASTREA_SHARED_QML_ROOT "/WindowControls.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto *controls = qobject_cast<QQuickItem *>(object.get());
    QVERIFY(controls);
    QQuickWindow window;
    window.resize(300, 100);
    controls->setParentItem(window.contentItem());
    window.show();
    window.requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    QQuickItem *maximize = nullptr;
    for (auto *item : controls->childItems()) {
        if (item->objectName() == QStringLiteral("maximizeWindowButton"))
            maximize = item;
    }
    QVERIFY(maximize);
    maximize->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(&window, Qt::Key_Space);
    QTRY_COMPARE(window.visibility(), QWindow::Maximized);
    QTest::keyClick(&window, Qt::Key_Space);
    QTRY_COMPARE(window.visibility(), QWindow::Windowed);
}

void WindowChromeTest::sharedControlsUseCompactThemeArtwork()
{
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(
        QStringLiteral(ASTREA_SHARED_QML_ROOT "/WindowControls.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto *controls = qobject_cast<QQuickItem *>(object.get());
    QVERIFY(controls);
    QQuickWindow window;
    controls->setParentItem(window.contentItem());
    window.resize(300, 100);
    window.show();
    window.requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    QTRY_COMPARE(controls->implicitWidth(), 66);
    int count = 0;
    for (auto *button : controls->childItems()) {
        if (!button->objectName().endsWith(QStringLiteral("WindowButton")))
            continue;
        ++count;
        auto *artwork = button->findChild<QQuickItem *>(QStringLiteral("windowControlArtwork"));
        QVERIFY(artwork);
        QCOMPARE(artwork->width(), 16);
        QCOMPARE(artwork->height(), 16);
        QTRY_COMPARE(artwork->property("status").toInt(), 1); // Image.Ready
        QVERIFY(artwork->property("source").toUrl().toString().contains(QStringLiteral("MacTahoe-Dark/assets/")));
    }
    QCOMPARE(count, 3);
}

void WindowChromeTest::resizeRegionsFollowWindowState()
{
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(
        QStringLiteral(ASTREA_EXPLORER_QML_ROOT "/components/layout/WindowResizeHandles.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto *handles = qobject_cast<QQuickItem *>(object.get());
    QVERIFY(handles);
    QQuickWindow window;
    window.resize(300, 200);
    handles->setParentItem(window.contentItem());
    handles->setWidth(300);
    handles->setHeight(200);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(handles->isEnabled());
    const auto edgesAt = [&](qreal x, qreal y) {
        auto *region = handles->childAt(x, y);
        return region ? region->property("edges").toInt() : 0;
    };
    QCOMPARE(edgesAt(1, 1), int(Qt::TopEdge | Qt::LeftEdge));
    QCOMPARE(edgesAt(299, 1), int(Qt::TopEdge | Qt::RightEdge));
    QCOMPARE(edgesAt(1, 199), int(Qt::BottomEdge | Qt::LeftEdge));
    QCOMPARE(edgesAt(299, 199), int(Qt::BottomEdge | Qt::RightEdge));
    QCOMPARE(edgesAt(150, 1), int(Qt::TopEdge));
    QCOMPARE(edgesAt(150, 199), int(Qt::BottomEdge));
    QCOMPARE(edgesAt(1, 100), int(Qt::LeftEdge));
    QCOMPARE(edgesAt(299, 100), int(Qt::RightEdge));
    QCOMPARE(edgesAt(150, 100), 0);
    window.showMaximized();
    QTRY_VERIFY(!handles->isEnabled());
    window.showFullScreen();
    QTRY_VERIFY(!handles->isEnabled());
    window.showNormal();
    QTRY_VERIFY(handles->isEnabled());
}

QTEST_MAIN(WindowChromeTest)
#include "tst_window_chrome.moc"
