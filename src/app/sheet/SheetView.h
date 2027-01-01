#pragma once

#include "app/sheet/SheetController.h"

#include <QColor>
#include <QPointer>
#include <QQuickItem>
#include <QTimer>

namespace loupe::app::sheet {

// The open drawing, drawn: pan with the middle button, zoom at the pointer with the wheel,
// click to measure. Lines are on the graphics card in the drawing's own units, so panning and
// zooming move them rather than building them again; what is seen close up is rebuilt finer
// on another thread a moment later.
class SheetView : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(QObject* sheet READ sheetObject WRITE setSheetObject NOTIFY sheetChanged)
    Q_PROPERTY(QColor paper MEMBER paper_ WRITE setPaper NOTIFY colorsChanged)
    Q_PROPERTY(QColor ink MEMBER ink_ WRITE setInk NOTIFY colorsChanged)
    Q_PROPERTY(QColor accent MEMBER accent_ WRITE setAccent NOTIFY colorsChanged)
    Q_PROPERTY(QColor measureColor MEMBER measureColor_ WRITE setMeasureColor NOTIFY colorsChanged)
    // Where the measurement is on screen, for its tag.
    Q_PROPERTY(QPointF markPosition READ markPosition NOTIFY markPositionChanged)
    // Of the size that shows the whole page.
    Q_PROPERTY(double zoom READ zoom NOTIFY markPositionChanged)
    // Drawn at least once since the page was shown.
    Q_PROPERTY(bool drawn READ drawn NOTIFY drawnChanged)

public:
    explicit SheetView(QQuickItem* parent = nullptr);
    ~SheetView() override;

    [[nodiscard]] QObject* sheetObject() const;
    void setSheetObject(QObject* sheet);
    void setPaper(const QColor& color);
    void setInk(const QColor& color);
    void setAccent(const QColor& color);
    void setMeasureColor(const QColor& color);
    [[nodiscard]] QPointF markPosition() const;
    [[nodiscard]] double zoom() const;
    [[nodiscard]] bool drawn() const noexcept { return drawn_; }

    Q_INVOKABLE void fit();
    Q_INVOKABLE void zoomBy(double factor);
    Q_INVOKABLE void zoomAt(QPointF point, double factor);
    Q_INVOKABLE void panBy(QPointF by);
    Q_INVOKABLE [[nodiscard]] QPointF toScreen(double x, double y) const;
    Q_INVOKABLE [[nodiscard]] QPointF fromScreen(double x, double y) const;

signals:
    void sheetChanged();
    void colorsChanged();
    void markPositionChanged();
    void drawnChanged();
    void pageStepRequested(int by);

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;
    void geometryChange(const QRectF& now, const QRectF& before) override;
    bool event(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseUngrabEvent() override;
    void hoverMoveEvent(QHoverEvent* event) override;
    void hoverLeaveEvent(QHoverEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    using Vec = loupe::sheet::Vec;
    using Box = loupe::sheet::Box;
    using Mesh = loupe::sheet::Mesh;
    [[nodiscard]] Vec drawingAt(QPointF point) const;
    [[nodiscard]] QPointF screenAt(Vec point) const;
    [[nodiscard]] Box visibleRegion() const;
    [[nodiscard]] double fitScale() const;
    void showPage();
    void moved();
    void rebuild();        // everything, as when a layer is switched
    void requestMesh(bool whole);
    [[nodiscard]] std::uint32_t colorOf(const loupe::sheet::Color& color) const;
    [[nodiscard]] Mesh markMesh() const;

    QPointer<SheetController> sheet_;
    std::shared_ptr<const PageScene> scene_;
    Vec centre_;
    double scale_{0};
    bool fitted_{true}; // showing the whole page, which a resize keeps
    std::shared_ptr<const Mesh> whole_;
    std::shared_ptr<const Mesh> detail_;
    bool wholeDirty_{false};
    bool detailDirty_{false};
    bool wordsDirty_{true};
    bool marksDirty_{true};
    bool drawn_{false};
    int meshGeneration_{0};
    bool meshing_{false};
    bool meshAgain_{false};
    QTimer detailTimer_;
    QPointF pressedAt_;
    QPointF lastAt_;
    Qt::MouseButton pressed_{Qt::NoButton};
    bool dragged_{false};
    QColor paper_{Qt::white};
    QColor ink_{Qt::black};
    QColor accent_{Qt::blue};
    QColor measureColor_{Qt::darkYellow};
};

} // namespace loupe::app::sheet
