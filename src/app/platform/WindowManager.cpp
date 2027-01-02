#include "app/platform/WindowManager.h"

#include "app/ApplicationController.h"
#include "app/DocumentTabs.h"
#include "app/platform/SessionStore.h"

#include <algorithm>

#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QScreen>

namespace loupe::app::platform {

WindowManager::WindowManager(QObject* parent)
    : QObject(parent)
{
}

void WindowManager::registerWindow(QObject* object)
{
    auto* window = qobject_cast<QQuickWindow*>(object);
    if (!window) return;
    for (const auto& known : windows_) if (known == window) return;
    windows_.append(window);
    // Keep the list in activation order, most recent last.
    connect(window, &QWindow::activeChanged, this, [this, window] {
        if (!window->isActive()) return;
        windows_.removeAll(window);
        windows_.append(window);
    });
    connect(window, &QObject::destroyed, this, [this] { windows_.removeAll(nullptr); });
}

QObject* WindowManager::dropTargetAt(const int x, const int y, QObject* excluding) const
{
    // Most recently active first: the one on top where windows overlap.
    for (auto it = windows_.crbegin(); it != windows_.crend(); ++it) {
        QQuickWindow* window = *it;
        if (!window || window == excluding || !window->isVisible()) continue;
        QVariant index;
        if (QMetaObject::invokeMethod(window, "tabDropIndexAt", Q_RETURN_ARG(QVariant, index), Q_ARG(QVariant, x), Q_ARG(QVariant, y))
            && index.toInt() >= 0)
            return window;
    }
    return nullptr;
}

QObject* WindowManager::preferredWindow() const
{
    for (auto it = windows_.crbegin(); it != windows_.crend(); ++it)
        if (*it && (*it)->isVisible()) return it->data();
    return nullptr;
}

QObject* WindowManager::openWindowWith(ApplicationController* document, QObject* fromWindow, const int x, const int y)
{
    auto* engine = fromWindow ? qmlEngine(fromWindow) : nullptr;
    if (!document || !engine) return nullptr;
    // From the same QML file the dragging window was made from, however it was loaded.
    const auto* context = qmlContext(fromWindow);
    QQmlComponent component(engine);
    if (context && context->baseUrl().isValid()) component.loadUrl(context->baseUrl());
    else component.loadFromModule(QStringLiteral("Loupe.App"), QStringLiteral("Main"));
    auto* object = component.createWithInitialProperties({{QStringLiteral("adoptDocument"), QVariant::fromValue(static_cast<QObject*>(document))}});
    auto* window = qobject_cast<QQuickWindow*>(object);
    if (!window) {
        qWarning("Could not open a new Loupe window: %s", qPrintable(component.errorString()));
        delete object;
        return nullptr;
    }
    QQmlEngine::setObjectOwnership(window, QQmlEngine::CppOwnership);
    if (auto* source = qobject_cast<QWindow*>(fromWindow)) window->resize(source->size());
    // Placed so the dragged tab lands under the pointer, roughly where it was let go.
    window->setPosition(x - 120, y - 20);
    window->show();
    window->requestActivate();
    // A closed window is gone for good, with its tabs and their workers.
    connect(window, &QWindow::visibleChanged, window, [window](const bool visible) {
        if (!visible) window->deleteLater();
    });
    registerWindow(window);
    return window;
}

bool WindowManager::saveSession()
{
    QVariantList windows;
    for (const auto& window : windows_) {
        if (!window || !window->isVisible()) continue;
        auto* documents = qobject_cast<DocumentTabs*>(window->property("documents").value<QObject*>());
        if (!documents) continue;
        QVariantList tabs;
        int active = 0;
        for (int index = 0; index < documents->count(); ++index) {
            const auto state = documents->documentAt(index)->sessionState();
            if (state.isEmpty()) continue;
            if (index == documents->activeIndex()) active = static_cast<int>(tabs.size());
            tabs.append(state);
        }
        if (tabs.isEmpty()) continue;
        windows.append(QVariantMap{{QStringLiteral("tabs"), tabs}, {QStringLiteral("active"), active},
                                   {QStringLiteral("geometry"), window->geometry()},
                                   {QStringLiteral("maximized"), window->visibility() == QWindow::Maximized},
                                   {QStringLiteral("fullScreen"), window->visibility() == QWindow::FullScreen}});
    }
    if (windows.isEmpty()) return false;
    const SessionStore store(sessionPath_.isEmpty() ? SessionStore::defaultPath() : sessionPath_);
    return store.save({{QStringLiteral("windows"), windows}});
}

void WindowManager::restoreSession(QObject* first)
{
    const SessionStore store(sessionPath_.isEmpty() ? SessionStore::defaultPath() : sessionPath_);
    const auto windows = store.take().value(QStringLiteral("windows")).toList();
    auto* target = qobject_cast<QQuickWindow*>(first);
    if (!target) return;
    QVector<QPointer<ApplicationController>> front;
    QVector<QPointer<ApplicationController>> behind;
    for (qsizetype number = 0; number < windows.size(); ++number) {
        const auto state = windows.at(number).toMap();
        const auto tabs = state.value(QStringLiteral("tabs")).toList();
        if (tabs.isEmpty()) continue;
        if (number > 0) {
            // openWindowWith makes a window around a document; the tabs come after it.
            auto* document = new ApplicationController;
            target = qobject_cast<QQuickWindow*>(openWindowWith(document, first, 0, 0));
            if (!target) {
                delete document;
                continue;
            }
        }
        auto* documents = qobject_cast<DocumentTabs*>(target->property("documents").value<QObject*>());
        if (!documents) continue;
        // Back where it was, unless that screen is gone.
        const auto geometry = state.value(QStringLiteral("geometry")).toRect();
        const auto screens = QGuiApplication::screens();
        if (geometry.isValid() && std::any_of(screens.cbegin(), screens.cend(), [&](const QScreen* screen) {
                const auto shown = screen->availableGeometry().intersected(geometry);
                return shown.width() > 200 && shown.height() > 100;
            }))
            target->setGeometry(geometry);
        if (state.value(QStringLiteral("maximized")).toBool()) target->showMaximized();
        else if (state.value(QStringLiteral("fullScreen")).toBool()) target->showFullScreen();

        const auto active = std::clamp(state.value(QStringLiteral("active")).toInt(), 0, static_cast<int>(tabs.size()) - 1);
        for (int index = 0; index < tabs.size(); ++index) {
            auto* document = index == 0 ? documents->documentAt(0) : documents->add();
            document->setSession(tabs.at(index).toMap());
            (index == active ? front : behind).append(document);
        }
        // Adopted rather than added, so it has not had the settings every file starts with.
        if (number > 0) emit documents->documentAdded(documents->documentAt(0));
        documents->setActiveIndex(active);
        connect(documents, &DocumentTabs::activeChanged, this, [this, documents] {
            if (auto* document = documents->active(); document && document->sessionWaiting()) openWaiting(document);
        });
    }
    waiting_ = front + behind;
    openNextWaiting();
}

void WindowManager::openWaiting(ApplicationController* document)
{
    waiting_.removeAll(document);
    document->openSession();
}

void WindowManager::openNextWaiting()
{
    if (opening_) disconnect(opening_, nullptr, this, nullptr);
    opening_.clear();
    while (!waiting_.isEmpty()) {
        const auto document = waiting_.takeFirst();
        // Closed meanwhile, or used for another file.
        if (!document || !document->sessionWaiting()) continue;
        document->openSession();
        // Its file is gone, or will not open: it says so, and the next one goes on.
        if (!document->importInProgress()) continue;
        opening_ = document;
        const auto proceed = [this, document] {
            if (document && document == opening_ && !document->importInProgress()) openNextWaiting();
        };
        connect(document, &ApplicationController::importProgressChanged, this, proceed, Qt::QueuedConnection);
        connect(document, &ApplicationController::documentStateChanged, this, proceed, Qt::QueuedConnection);
        connect(document, &QObject::destroyed, this, [this] { openNextWaiting(); }, Qt::QueuedConnection);
        return;
    }
}

} // namespace loupe::app::platform
