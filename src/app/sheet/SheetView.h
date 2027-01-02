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
    // By key, as in the theme, for measurements kept in the view.
    Q_PROPERTY(QVariantMap pinColors MEMBER pinColors_ WRITE setPinColors NOTIFY colorsChanged)
    // Where the measurement's value goes on screen, for its tag.
    Q_PROPERTY(QPointF markPosition READ markPosition NOTIFY markPositionChanged)
    // Of the size that shows the whole page.
    Q_PROPERTY(double zoom READ zoom NOTIFY markPositionChanged)
    // Pixels for one unit of the drawing.
    Q_PROPERTY(double pixelsPerUnit READ pixelsPerUnit NOTIFY markPositionChanged)
    // Changes when the view moves, for what is placed with toScreen().
    Q_PROPERTY(int revision READ revision NOTIFY markPositionChanged)
    // The selection's handles on screen: {kind, index, x, y, turn, lit}.
    Q_PROPERTY(QVariantList grips READ grips NOTIFY gripsChanged)
    // Whether the pointer picks what to measure. Off, a drawing is only looked at.
    Q_PROPERTY(bool measuring READ measuring WRITE setMeasuring NOTIFY measuringChanged)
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
    void setPinColors(const QVariantMap& colors);
    [[nodiscard]] QPointF markPosition() const;
    [[nodiscard]] int revision() const noexcept { return revision_; }
    [[nodiscard]] double zoom() const;
    [[nodiscard]] double pixelsPerUnit() const noexcept { return scale_; }
    [[nodiscard]] QVariantList grips() const;
    [[nodiscard]] bool drawn() const noexcept { return drawn_; }
    [[nodiscard]] bool measuring() const noexcept { return measuring_; }
    void setMeasuring(bool measuring);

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
    void measuringChanged();
    // Escape with nothing picked: Measure is done.
    void measuringDone();
    void gripsChanged();
    void pageStepRequested(int by);

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;
    void geometryChange(const QRectF& now, const QRectF& before) override;
    bool event(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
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
    void marksMoved();
    void rebuild();        // everything, as when a layer is switched
    void requestMesh(bool whole);
    [[nodiscard]] std::uint32_t colorOf(const loupe::sheet::Color& color) const;
    [[nodiscard]] Mesh markMesh() const;
    void notesMoved();
    void showCursor();
    [[nodiscard]] bool editing() const;
    [[nodiscard]] SheetEdit::Pointer pointerAt(QPointF point, Qt::KeyboardModifiers modifiers) const;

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
    bool notesDirty_{true};
    int revision_{0};
    bool drawn_{false};
    int meshGeneration_{0};
    bool meshing_{false};
    bool meshAgain_{false};
    QTimer detailTimer_;
    QPointF pressedAt_;
    QPointF lastAt_;
    Qt::MouseButton pressed_{Qt::NoButton};
    bool dragged_{false};
    bool twice_{false};
    QColor paper_{Qt::white};
    QColor ink_{Qt::black};
    QColor accent_{Qt::blue};
    QColor measureColor_{Qt::darkYellow};
    bool measuring_{false};
    QVariantMap pinColors_;
};

} // namespace loupe::app::sheet
