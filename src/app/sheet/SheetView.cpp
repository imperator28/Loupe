#include "app/sheet/SheetView.h"

#include "app/sheet/SheetExport.h"

#include <QFutureWatcher>
#include <QMatrix4x4>
#include <QNativeGestureEvent>
#include <QQuickWindow>
#include <QSGGeometryNode>
#include <QSGMaterial>
#include <QSGMaterialShader>
#include <QSGOpacityNode>
#include <QSGTextNode>
#include <QTextLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <numbers>
#include <tuple>

namespace loupe::app::sheet {
namespace {

using namespace loupe::sheet;

constexpr double kReach = 8;           // pixels from the pointer that still count as on a line
constexpr double kSmallestText = 3;    // pixels tall, below which words are bars in the mesh
constexpr double kMostZoom = 1e5;      // of the whole page

static_assert(sizeof(Corner) == 9 * sizeof(float));

// --- lines ------------------------------------------------------------------------------------

class LineMaterial;
class LineShader final : public QSGMaterialShader {
public:
    LineShader()
    {
        setShaderFileName(VertexStage, QStringLiteral(":/loupe/sheet/shaders/sheet-line.vert.qsb"));
        setShaderFileName(FragmentStage, QStringLiteral(":/loupe/sheet/shaders/sheet-line.frag.qsb"));
    }
    bool updateUniformData(RenderState& state, QSGMaterial* material, QSGMaterial* before) override;
};

class LineMaterial final : public QSGMaterial {
public:
    LineMaterial()
    {
        setFlag(Blending);
        setFlag(NoBatching); // one mesh, widened by its own scale
    }
    QSGMaterialType* type() const override
    {
        static QSGMaterialType type;
        return &type;
    }
    QSGMaterialShader* createShader(QSGRendererInterface::RenderMode) const override { return new LineShader; }
    int compare(const QSGMaterial* other) const override { return this < other ? -1 : this == other ? 0 : 1; }
    float pixelsPerUnit{1};
};

bool LineShader::updateUniformData(RenderState& state, QSGMaterial* material, QSGMaterial*)
{
    auto* data = state.uniformData()->data();
    const auto matrix = state.combinedMatrix();
    std::memcpy(data, matrix.constData(), 64);
    const auto ratio = state.devicePixelRatio();
    const auto screen = state.viewportRect();
    // The last two start at the next multiple of 8 bytes, as the shader lays them out.
    const float rest[6]{state.opacity(), static_cast<LineMaterial*>(material)->pixelsPerUnit * ratio, ratio, 0, static_cast<float>(screen.width()), static_cast<float>(screen.height())};
    std::memcpy(data + 64, rest, sizeof rest);
    return true;
}

// A mesh, where the view has it: in drawing units from the mesh's origin, which keeps them
// small enough for the graphics card however far from zero the drawing is.
class MeshNode final : public QSGTransformNode {
public:
    MeshNode()
    {
        node_ = new QSGGeometryNode;
        node_->setMaterial(new LineMaterial);
        node_->setFlags(QSGNode::OwnsMaterial | QSGNode::OwnsGeometry | QSGNode::OwnedByParent);
        setMesh({});
        appendChildNode(node_);
    }
    void setMesh(const Mesh& mesh)
    {
        static const QSGGeometry::Attribute attributes[]{
            QSGGeometry::Attribute::create(0, 2, QSGGeometry::FloatType, true),
            QSGGeometry::Attribute::create(1, 2, QSGGeometry::FloatType),
            QSGGeometry::Attribute::create(2, 2, QSGGeometry::FloatType),
            QSGGeometry::Attribute::create(3, 2, QSGGeometry::FloatType),
            QSGGeometry::Attribute::create(4, 4, QSGGeometry::UnsignedByteType),
        };
        static const QSGGeometry::AttributeSet set{5, sizeof(Corner), attributes};
        auto* geometry = new QSGGeometry(set, static_cast<int>(mesh.corners.size()), static_cast<int>(mesh.triangles.size()), QSGGeometry::UnsignedIntType);
        geometry->setDrawingMode(QSGGeometry::DrawTriangles);
        if (!mesh.corners.empty()) std::memcpy(geometry->vertexData(), mesh.corners.data(), mesh.corners.size() * sizeof(Corner));
        if (!mesh.triangles.empty()) std::memcpy(geometry->indexData(), mesh.triangles.data(), mesh.triangles.size() * sizeof(std::uint32_t));
        node_->setGeometry(geometry);
        origin_ = mesh.origin;
    }
    // `at` is where the mesh's origin is on screen.
    template <typename Place>
    void place(const Place& toScreen, const double scale)
    {
        const QPointF at = toScreen(origin_);
        QMatrix4x4 matrix;
        matrix.translate(static_cast<float>(at.x()), static_cast<float>(at.y()));
        matrix.scale(static_cast<float>(scale), static_cast<float>(-scale));
        setMatrix(matrix);
        static_cast<LineMaterial*>(node_->material())->pixelsPerUnit = static_cast<float>(scale);
        node_->markDirty(QSGNode::DirtyMaterial);
    }

private:
    QSGGeometryNode* node_{};
    Vec origin_;
};

// --- words ------------------------------------------------------------------------------------

// Words of one size, direction and colour, as one node: a drawing has few of those, and
// thousands of words.
class WordsNode final : public QSGTransformNode {
public:
    Affine placed;      // the first of them; the rest are laid out from it
    double height{};    // in drawing units
    QSGOpacityNode* shown{};
    QSGTextNode* text{};
};

} // namespace

class SheetNode final : public QSGNode {
public:
    SheetNode()
    {
        appendChildNode(&whole);
        appendChildNode(&detail);
        appendChildNode(&words);
        appendChildNode(&notes);
        appendChildNode(&marks);
        for (QSGNode* node : {static_cast<QSGNode*>(&whole), static_cast<QSGNode*>(&detail), static_cast<QSGNode*>(&words), static_cast<QSGNode*>(&notes),
                              static_cast<QSGNode*>(&marks)})
            node->setFlag(QSGNode::OwnedByParent, false);
    }
    ~SheetNode() override { removeAllChildNodes(); }
    MeshNode whole;
    MeshNode detail;
    QSGNode words;
    QSGNode notes; // in layers, where something added covers what was before it
    MeshNode marks;
    std::vector<WordsNode*> groups;
    std::vector<MeshNode*> noteMeshes;
    std::vector<WordsNode*> noteGroups;
};

// --- the view ---------------------------------------------------------------------------------

SheetView::SheetView(QQuickItem* parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents);
    setFlag(ItemIsFocusScope, false);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::MiddleButton | Qt::RightButton);
    setAcceptHoverEvents(true);
    setActiveFocusOnTab(true);
    setClip(true);
    detailTimer_.setSingleShot(true);
    detailTimer_.setInterval(60);
    connect(&detailTimer_, &QTimer::timeout, this, [this] { requestMesh(false); });
}

SheetView::~SheetView() = default;

QObject* SheetView::sheetObject() const { return sheet_; }

void SheetView::setSheetObject(QObject* sheet)
{
    auto* controller = qobject_cast<SheetController*>(sheet);
    if (controller == sheet_) return;
    if (sheet_) {
        disconnect(sheet_, nullptr, this, nullptr);
        disconnect(&sheet_->measure(), nullptr, this, nullptr);
        disconnect(&sheet_->edit(), nullptr, this, nullptr);
    }
    sheet_ = controller;
    if (sheet_) {
        connect(sheet_, &SheetController::pageChanged, this, &SheetView::showPage);
        connect(sheet_, &SheetController::shownChanged, this, [this] {
            // The same page, perhaps with its layers drawn another way.
            if (const auto now = sheet_->current(); now && scene_ && now->scene.page == scene_->scene.page && now->scene.document == scene_->scene.document) scene_ = now;
            rebuild();
        });
        const auto& measure = sheet_->measure();
        connect(&measure, &SheetMeasure::changed, this, &SheetView::marksMoved);
        connect(&measure, &SheetMeasure::pinnedChanged, this, &SheetView::marksMoved);
        connect(&measure, &SheetMeasure::hoverChanged, this, [this] {
            marksDirty_ = true;
            update();
        });
        const auto& edit = sheet_->edit();
        connect(&edit, &SheetEdit::drawingChanged, this, &SheetView::notesMoved);
        connect(&edit, &SheetEdit::changed, this, &SheetView::notesMoved);
        connect(&edit, &SheetEdit::selectionChanged, this, &SheetView::notesMoved);
        connect(&edit, &SheetEdit::toolChanged, this, [this] {
            showCursor();
            if (sheet_->edit().active()) sheet_->measure().hoverNothing();
        });
        connect(sheet_, &SheetController::goTo, this, [this](const double x, const double y, const double w, const double h) {
            centre_ = {x, y};
            scale_ = std::min({width() / std::max(w * 4, 1e-9), height() / std::max(h * 4, 1e-9), fitScale() * 40});
            fitted_ = false;
            moved();
        });
    }
    emit sheetChanged();
    showPage();
}

void SheetView::setPaper(const QColor& color)
{
    if (paper_ == color) return;
    paper_ = color;
    emit colorsChanged();
    rebuild();
}
void SheetView::setInk(const QColor& color)
{
    if (ink_ == color) return;
    ink_ = color;
    emit colorsChanged();
    rebuild();
}
void SheetView::setAccent(const QColor& color)
{
    if (accent_ == color) return;
    accent_ = color;
    marksDirty_ = true;
    emit colorsChanged();
    update();
}
void SheetView::setMeasureColor(const QColor& color)
{
    if (measureColor_ == color) return;
    measureColor_ = color;
    marksDirty_ = true;
    emit colorsChanged();
    update();
}

void SheetView::setPinColors(const QVariantMap& colors)
{
    if (pinColors_ == colors) return;
    pinColors_ = colors;
    marksDirty_ = true;
    emit colorsChanged();
    update();
}

Vec SheetView::drawingAt(const QPointF point) const
{
    return scale_ > 0 ? Vec{centre_.x + (point.x() - width() / 2) / scale_, centre_.y - (point.y() - height() / 2) / scale_} : Vec{};
}
QPointF SheetView::screenAt(const Vec point) const
{
    return {width() / 2 + (point.x - centre_.x) * scale_, height() / 2 - (point.y - centre_.y) * scale_};
}
QPointF SheetView::toScreen(const double x, const double y) const { return screenAt({x, y}); }
QPointF SheetView::fromScreen(const double x, const double y) const
{
    const auto at = drawingAt({x, y});
    return {at.x, at.y};
}

Box SheetView::visibleRegion() const
{
    Box box;
    box.add(drawingAt({0, 0}));
    box.add(drawingAt({width(), height()}));
    return box;
}

double SheetView::fitScale() const
{
    if (!scene_ || width() <= 0 || height() <= 0) return 0;
    const auto& box = scene_->scene.box;
    // Clear of the toolbar at the bottom and the measurement at the top.
    constexpr double kMargin = 24;
    const auto across = std::max(1.0, width() - 2 * kMargin) / std::max(box.width(), 1e-9);
    const auto up = std::max(1.0, height() - 2 * kMargin - 56) / std::max(box.height(), 1e-9);
    const auto scale = std::min(across, up);
    return std::isfinite(scale) && box.valid() ? std::min(scale, 1e9) : 1;
}

double SheetView::zoom() const
{
    const auto whole = fitScale();
    return whole > 0 ? scale_ / whole : 1;
}

void SheetView::fit()
{
    if (!scene_) return;
    const auto& box = scene_->scene.box;
    scale_ = fitScale();
    if (scale_ <= 0) return;
    centre_ = box.valid() ? Vec{(box.minX + box.maxX) / 2, (box.minY + box.maxY) / 2 - 28 / scale_} : Vec{};
    fitted_ = true;
    moved();
}

void SheetView::showPage()
{
    scene_ = sheet_ ? sheet_->current() : nullptr;
    whole_.reset();
    detail_.reset();
    wholeDirty_ = detailDirty_ = wordsDirty_ = marksDirty_ = notesDirty_ = true;
    if (std::exchange(drawn_, false)) emit drawnChanged();
    if (scene_) {
        if (const auto view = sheet_->view(); view.scale > 0) {
            centre_ = view.centre;
            scale_ = view.scale;
            fitted_ = false;
            moved();
        } else {
            fit();
        }
        requestMesh(true);
    }
    update();
}

void SheetView::geometryChange(const QRectF& now, const QRectF& before)
{
    QQuickItem::geometryChange(now, before);
    if (!scene_ || now.size() == before.size() || now.isEmpty()) return;
    if (fitted_ || scale_ <= 0) fit();
    else moved();
    if (!whole_) requestMesh(true);
}

void SheetView::moved()
{
    if (sheet_ && scene_ && scale_ > 0) sheet_->setView({centre_, fitted_ ? 0 : scale_});
    detailTimer_.start();
    marksMoved(); // their sizes are in pixels
}

void SheetView::marksMoved()
{
    marksDirty_ = true;
    ++revision_;
    emit markPositionChanged();
    emit gripsChanged();
    update();
}

void SheetView::notesMoved()
{
    notesDirty_ = marksDirty_ = true;
    emit gripsChanged();
    update();
}

void SheetView::setMeasuring(const bool measuring)
{
    if (measuring_ == measuring) return;
    measuring_ = measuring;
    if (!measuring && sheet_) sheet_->measure().hoverNothing();
    emit measuringChanged();
}

void SheetView::showCursor()
{
    const auto shape = editing() ? sheet_->edit().cursor() : Qt::ArrowCursor;
    if (shape == Qt::ArrowCursor) unsetCursor();
    else if (cursor().shape() != shape) setCursor(shape);
}

QVariantList SheetView::grips() const
{
    QVariantList list;
    if (!editing() || scale_ <= 0) return list;
    using Grip = SheetEdit::Grip;
    const auto& edit = sheet_->edit();
    const auto note = edit.gripped();
    for (const auto& point : edit.grips(1 / scale_)) {
        const auto* kind = point.grip == Grip::Corner ? "corner" : point.grip == Grip::Side ? "side" : point.grip == Grip::Turn ? "turn" : point.grip == Grip::Radius ? "radius"
            : point.grip == Grip::Node ? "node" : point.grip == Grip::Between ? "between" : point.grip == Grip::Place ? "place" : "handle";
        const auto at = screenAt(point.at);
        list.append(QVariantMap{{QStringLiteral("kind"), QString::fromLatin1(kind)}, {QStringLiteral("x"), at.x()}, {QStringLiteral("y"), at.y()},
                                {QStringLiteral("turn"), note ? -note->turn * 180 / std::numbers::pi : 0}, {QStringLiteral("lit"), point.grip == Grip::Node && point.index == edit.activeNode()}});
    }
    return list;
}

bool SheetView::editing() const { return sheet_ && sheet_->edit().active(); }

SheetEdit::Pointer SheetView::pointerAt(const QPointF point, const Qt::KeyboardModifiers modifiers) const
{
    return {drawingAt(point), kReach / scale_, (modifiers & Qt::ShiftModifier) != 0, twice_, (modifiers & Qt::AltModifier) != 0, 1 / scale_};
}

void SheetView::panBy(const QPointF by)
{
    if (scale_ <= 0) return;
    centre_ = {centre_.x - by.x() / scale_, centre_.y + by.y() / scale_};
    fitted_ = false;
    moved();
}

void SheetView::zoomAt(const QPointF point, const double factor)
{
    const auto whole = fitScale();
    if (scale_ <= 0 || whole <= 0 || !(factor > 0)) return;
    const auto scale = std::clamp(scale_ * factor, whole * 0.2, whole * kMostZoom);
    const auto under = drawingAt(point);
    scale_ = scale;
    // What is under the pointer stays there.
    centre_ = {under.x - (point.x() - width() / 2) / scale, under.y + (point.y() - height() / 2) / scale};
    fitted_ = false;
    moved();
}

void SheetView::zoomBy(const double factor) { zoomAt({width() / 2, height() / 2}, factor); }

QPointF SheetView::markPosition() const
{
    if (!sheet_) return {};
    const auto at = SheetMeasure::tagAt(sheet_->measure().picks(), sheet_->measure().outcome());
    return at ? screenAt(*at) : QPointF(-1e6, -1e6);
}

// --- building ---------------------------------------------------------------------------------

std::uint32_t SheetView::colorOf(const Color& color) const
{
    auto shown = color.kind == Color::Kind::Rgb ? QColor::fromRgb(color.rgb) : ink_;
    // Colours are chosen on a black or a white background; on the other one, yellow or navy
    // all but disappears. Those keep their hue and move away from the background.
    const auto light = [](const QColor& c) { return 0.2126 * std::pow(c.redF(), 2.2) + 0.7152 * std::pow(c.greenF(), 2.2) + 0.0722 * std::pow(c.blueF(), 2.2); };
    const auto behind = light(paper_);
    const auto contrast = [&](const QColor& c) { return (std::max(light(c), behind) + 0.05) / (std::min(light(c), behind) + 0.05); };
    for (int step = 0; step < 12 && contrast(shown) < 3.2; ++step) {
        float h = 0;
        float s = 0;
        float l = 0;
        shown.getHslF(&h, &s, &l);
        shown.setHslF(std::max(h, 0.0F), s, std::clamp(l + (behind > 0.2 ? -0.06F : 0.06F), 0.0F, 1.0F));
    }
    return 0xFF000000u | static_cast<std::uint32_t>(shown.blue()) << 16 | static_cast<std::uint32_t>(shown.green()) << 8 | static_cast<std::uint32_t>(shown.red());
}

void SheetView::rebuild()
{
    wordsDirty_ = notesDirty_ = marksDirty_ = true;
    requestMesh(true);
}

void SheetView::requestMesh(const bool whole)
{
    if (!scene_ || !sheet_ || scale_ <= 0 || width() <= 0) return;
    const auto view = visibleRegion();
    if (!whole) {
        // Near enough what is already there.
        const auto fits = [&](const std::shared_ptr<const Mesh>& mesh) {
            return mesh && mesh->region.contains(view.within(scene_->scene.box.grown(1e-6))) && scale_ < mesh->scale * 1.5 && scale_ > mesh->scale / 2.5;
        };
        if (fits(detail_) || fits(whole_)) return;
    }
    if (meshing_ && !whole) {
        meshAgain_ = true;
        return;
    }
    const auto generation = ++meshGeneration_;
    meshing_ = true;
    MeshOptions options;
    options.scale = whole ? fitScale() : scale_;
    options.region = whole ? scene_->scene.box.grown(1) : view.grown(std::max(view.width(), view.height()) / 2);
    options.minimumTextPixels = kSmallestText;
    // Every colour looked up here, on this thread: the other one must not read the view.
    std::map<std::uint32_t, std::uint32_t> colors;
    for (const auto& item : scene_->scene.items) colors.try_emplace(item.color.kind == Color::Kind::Rgb ? item.color.rgb : 0xFF000000u, 0);
    for (auto& [key, value] : colors) value = colorOf(key == 0xFF000000u ? Color{Color::Kind::Foreground, 0} : Color{Color::Kind::Rgb, key});
    options.color = [colors = std::move(colors)](const Color& color) { return colors.at(color.kind == Color::Kind::Rgb ? color.rgb : 0xFF000000u); };

    auto* watcher = new QFutureWatcher<std::shared_ptr<const Mesh>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, whole, generation] {
        watcher->deleteLater();
        if (generation != meshGeneration_) return;
        meshing_ = false;
        if (whole) {
            whole_ = watcher->result();
            detail_.reset();
            wholeDirty_ = detailDirty_ = true;
        } else {
            detail_ = watcher->result();
            detailDirty_ = true;
        }
        update();
        if (std::exchange(meshAgain_, false) || whole) requestMesh(false);
    });
    watcher->setFuture(QtConcurrent::run([scene = scene_, shown = sheet_->shown(), options = std::move(options)]() -> std::shared_ptr<const Mesh> {
        return std::make_shared<const Mesh>(buildMesh(scene->scene, shown, options));
    }));
}

// What is picked and measured, over the drawing.
Mesh SheetView::markMesh() const
{
    Mesh mesh;
    if (!sheet_ || !scene_ || scale_ <= 0) return mesh;
    mesh.origin = centre_;
    const auto& scene = scene_->scene;
    const auto& measured = sheet_->measure();
    const auto pack = [](const QColor& c, const double alpha) {
        return static_cast<std::uint32_t>(std::lround(alpha * 255)) << 24 | static_cast<std::uint32_t>(c.blue()) << 16 | static_cast<std::uint32_t>(c.green()) << 8
            | static_cast<std::uint32_t>(c.red());
    };
    const auto local = [&](const Vec p) { return std::pair{static_cast<float>(p.x - mesh.origin.x), static_cast<float>(p.y - mesh.origin.y)}; };
    const auto line = [&](const Vec a, const Vec b, const double pixels, const std::uint32_t color) {
        auto along = unit(b - a);
        if (along.x == 0 && along.y == 0) along = {1, 0};
        const auto base = static_cast<std::uint32_t>(mesh.corners.size());
        const auto [ax, ay] = local(a);
        const auto [bx, by] = local(b);
        const auto dx = static_cast<float>(along.x);
        const auto dy = static_cast<float>(along.y);
        const auto wide = static_cast<float>(pixels);
        mesh.corners.push_back({ax, ay, dx, dy, -1, -1, wide, 0, color});
        mesh.corners.push_back({ax, ay, dx, dy, 1, -1, wide, 0, color});
        mesh.corners.push_back({bx, by, dx, dy, 1, 1, wide, 0, color});
        mesh.corners.push_back({bx, by, dx, dy, -1, 1, wide, 0, color});
        for (const auto corner : {0u, 1u, 2u, 0u, 2u, 3u}) mesh.triangles.push_back(base + corner);
    };
    const auto path = [&](const std::vector<Vec>& points, const double pixels, const std::uint32_t color) {
        for (std::size_t i = 1; i < points.size(); ++i) line(points[i - 1], points[i], pixels, color);
    };
    const auto ring = [&](const Vec at, const double radius, const double pixels, const std::uint32_t color) {
        std::vector<Vec> points;
        for (int i = 0; i <= 20; ++i) points.push_back(at + Vec{std::cos(i * std::numbers::pi / 10), std::sin(i * std::numbers::pi / 10)} * (radius / scale_));
        path(points, pixels, color);
    };
    const auto disc = [&](const Vec at, const double radius, const std::uint32_t color) { ring(at, radius / 2, radius, color); };
    const auto outline = [&](const Scene& in, const Target& target, const double pixels, const std::uint32_t color) {
        if (target.kind == Target::Kind::Point || target.kind == Target::Kind::None) return;
        std::vector<Vec> points;
        flatten(in, in.prims[target.prim], 0.2 / scale_, points);
        // Only the part that shows, when far zoomed in on something large.
        if (points.size() < 20'000) path(points, pixels, color);
    };

    // A set of picks and what they measure; kept ones thinner, under the one in progress.
    const auto show = [&](const Scene& in, const std::vector<SheetMeasure::Pick>& picks, const Measurement& m, const QColor& color, const bool kept) {
        const auto solid = pack(color, 1);
        for (const auto& pick : picks) {
            const auto& region = pick.region;
            if (region.closed) {
                std::vector<Vec> triangles;
                triangulate(region.loops, triangles);
                for (const auto& p : triangles) {
                    const auto [x, y] = local(p);
                    mesh.triangles.push_back(static_cast<std::uint32_t>(mesh.corners.size()));
                    mesh.corners.push_back({x, y, 0, 0, 0, 0, 0, 0, pack(color, kept ? 0.1 : 0.18)});
                }
                for (auto loop : region.loops) {
                    if (!loop.empty()) loop.push_back(loop.front());
                    path(loop, 2, solid);
                }
            }
            for (const auto& [from, to] : region.gaps) {
                line(from, to, 2, solid);
                ring((from + to) * 0.5, std::max(9.0, length(to - from) * scale_ / 2 + 5), 2, solid);
            }
            outline(in, pick.target, kept ? 2 : 3, solid);
            if (pick.target.kind == Target::Kind::Point) disc(pick.target.at, 4, solid);
        }
        if (m.valid && (m.mark == Measurement::Mark::Distance || m.mark == Measurement::Mark::Radius)) {
            line(m.from, m.to, 1.5, solid);
            disc(m.from, 3, solid);
            disc(m.to, 3, solid);
        }
        if (m.valid && m.mark == Measurement::Mark::Angle) {
            const auto one = unit(m.from - m.corner);
            const auto other = unit(m.to - m.corner);
            const auto radius = 36 / scale_;
            const auto start = std::atan2(one.y, one.x);
            const auto sweep = std::atan2(cross(one, other), dot(one, other));
            std::vector<Vec> points;
            for (int i = 0; i <= 24; ++i) points.push_back(m.corner + Vec{std::cos(start + sweep * i / 24), std::sin(start + sweep * i / 24)} * radius);
            path(points, 1.5, solid);
            line(m.corner, m.corner + one * (radius * 1.25), 1, solid);
            line(m.corner, m.corner + other * (radius * 1.25), 1, solid);
        }
    };
    if (editing()) {
        const auto& edit = sheet_->edit();
        const auto entities = [&](const std::vector<std::uint32_t>& list, const double pixels, const std::uint32_t color) {
            if (list.empty()) return;
            std::vector<char> in(scene.entityBoxes.size(), 0);
            for (const auto entity : list)
                if (entity < in.size()) in[entity] = 1;
            const auto view = visibleRegion();
            std::vector<Vec> points;
            for (const auto& item : scene.items) {
                // What is off the screen, or so much that it is one block of colour anyway, is left out.
                if (!in[item.entity] || !item.box.intersects(view) || mesh.corners.size() > 2'000'000) continue;
                for (auto p = item.first; p < item.first + item.count; ++p) {
                    const auto& prim = scene.prims[p];
                    if (prim.kind == Prim::Kind::Text) {
                        // Turned with the words.
                        auto quad = textQuad(scene, prim);
                        const auto along = unit(quad[1] - quad[0]) * (2 / scale_);
                        const auto up = unit(quad[3] - quad[0]) * (2 / scale_);
                        quad = {quad[0] - along - up, quad[1] + along - up, quad[2] + along + up, quad[3] - along + up};
                        path({quad[0], quad[1], quad[2], quad[3], quad[0]}, 1.5, color);
                        continue;
                    }
                    points.clear();
                    flatten(scene, prim, 0.3 / scale_, points);
                    path(points, pixels, color);
                }
            }
        };
        const auto notes = [&](const std::vector<std::uint32_t>& ids, const double pixels, const std::uint32_t color) {
            if (ids.empty()) return;
            for (const auto& note : edit.notesShown()) {
                if (std::find(ids.begin(), ids.end(), note.id) == ids.end() || note.id == 0) continue;
                const auto shape = shapeOf(note, edit.style());
                for (const auto* lines : {&shape.strokes, &shape.marks})
                    for (const auto& stroke : *lines) path(stroke, pixels, color);
                for (const auto& label : shape.labels) {
                    const auto wide = edit.style().width(label.text, label.font) * label.height;
                    const auto pad = 3 / scale_;
                    const Vec up{-label.along.y, label.along.x};
                    const auto from = (label.centred ? label.at - label.along * (wide / 2) : label.at) - label.along * pad - up * (pad + label.height * 0.2);
                    const auto across = label.along * (wide + 2 * pad);
                    const auto rise = up * (label.height * 1.2 + 2 * pad);
                    path({from, from + across, from + across + rise, from + rise, from}, 1.5, color);
                }
            }
        };
        const auto soft = pack(accent_, 0.5);
        if (const auto entity = edit.hoveredEntity()) entities({*entity}, 4, soft);
        // What is selected has its handles already.
        if (const auto note = edit.hoveredNote(); note && std::ranges::find(edit.selectedNotes(), *note) == edit.selectedNotes().end()) notes({*note}, 4, soft);
        entities(edit.selectedEntities(), 3, pack(accent_, 0.9));
        if (const auto one = edit.gripped()) {
            const auto accent = pack(accent_, 1);
            if (hasFrame(*one)) {
                const auto frame = frameOf(*one, edit.style());
                path({frame.at(-1, 1), frame.at(1, 1), frame.at(1, -1), frame.at(-1, -1), frame.at(-1, 1)}, 1.25, accent);
                if (one->kind != Note::Kind::Circle && !edit.grips(1 / scale_).empty()) line(frame.at(0, 1), frame.at(0, 1) + Vec{-frame.along.y, frame.along.x} * (19 / scale_), 1.25, accent);
            } else {
                notes(edit.selectedNotes(), 1.25, accent);
                for (const auto& point : edit.grips(1 / scale_))
                    if (point.grip == SheetEdit::Grip::In || point.grip == SheetEdit::Grip::Out) line(nodesOf(*one)[static_cast<std::size_t>(point.index)].at, point.at, 1.25, accent);
            }
        } else {
            notes(edit.selectedNotes(), 3, pack(accent_, 0.45));
        }
        if (const auto band = edit.band()) {
            const std::array<Vec, 4> corners{Vec{band->minX, band->minY}, Vec{band->maxX, band->minY}, Vec{band->maxX, band->maxY}, Vec{band->minX, band->maxY}};
            for (const auto i : {0, 1, 2, 0, 2, 3}) {
                const auto [x, y] = local(corners[static_cast<std::size_t>(i)]);
                mesh.triangles.push_back(static_cast<std::uint32_t>(mesh.corners.size()));
                mesh.corners.push_back({x, y, 0, 0, 0, 0, 0, 0, pack(accent_, 0.12)});
            }
            const std::vector<Vec> edge{corners[0], corners[1], corners[2], corners[3], corners[0]};
            if (edit.bandTouches()) {
                std::vector<Vec> pieces;
                double phase = 0;
                dash(edge, {5 / scale_, -4 / scale_}, 1, phase, pieces);
                for (std::size_t i = 0; i + 1 < pieces.size(); i += 2) line(pieces[i], pieces[i + 1], 1.25, pack(accent_, 1));
            } else {
                path(edge, 1.25, pack(accent_, 1));
            }
        }
        return mesh;
    }
    for (const auto* pin : measured.pinsShown()) show(*pin->scene, pin->picks, pin->outcome.measurement, pinColors_.value(pin->color, measureColor_).value<QColor>(), true);
    if (!measured.scene()) return mesh;
    const auto& on = *measured.scene();
    show(on, measured.picks(), measured.outcome().measurement, measureColor_, false);
    // What a click would take; the overlay marks the point itself.
    if (const auto& hover = measured.hovered()) {
        const auto& target = hover->target;
        outline(on, target, 4, pack(accent_, 0.55));
        // A circle's centre can be picked too, and nothing else says where it is.
        const auto onIt = target.kind != Target::Kind::Point || hover->snap == SnapKind::On || hover->snap == SnapKind::Middle;
        if (onIt && !hover->free && target.kind != Target::Kind::None && on.prims[target.prim].kind == Prim::Kind::Arc) {
            const auto& prim = on.prims[target.prim];
            const auto arm = 5 / scale_;
            const auto faint = pack(accent_, 0.8);
            line(prim.a - Vec{arm, 0}, prim.a + Vec{arm, 0}, 1.5, faint);
            line(prim.a - Vec{0, arm}, prim.a + Vec{0, arm}, 1.5, faint);
        }
    }
    return mesh;
}

QSGNode* SheetView::updatePaintNode(QSGNode* old, UpdatePaintNodeData*)
{
    auto* node = static_cast<SheetNode*>(old);
    if (!scene_ || !sheet_ || scale_ <= 0 || width() <= 0 || height() <= 0) {
        delete node;
        return nullptr;
    }
    if (!node) {
        node = new SheetNode;
        wholeDirty_ = detailDirty_ = wordsDirty_ = marksDirty_ = notesDirty_ = true;
    }
    const auto place = [this](const Vec p) { return screenAt(p); };
    static const Mesh nothing;
    if (std::exchange(wholeDirty_, false)) node->whole.setMesh(whole_ ? *whole_ : nothing);
    if (std::exchange(detailDirty_, false)) node->detail.setMesh(detail_ ? *detail_ : nothing);
    // The finer one where it reaches; the whole page's until then.
    const auto view = visibleRegion().within(scene_->scene.box);
    const auto fine = detail_ && (!view.valid() || detail_->region.contains(view)) && scale_ > detail_->scale / 4;
    const auto away = [](Vec) { return QPointF(-1e6, -1e6); };
    if (fine) {
        node->whole.place(away, 1e-6);
        node->detail.place(place, scale_);
    } else {
        node->whole.place(place, scale_);
        node->detail.place(away, 1e-6);
    }
    if (std::exchange(marksDirty_, false)) node->marks.setMesh(markMesh());
    node->marks.place(place, scale_);

    const auto notes = std::exchange(notesDirty_, false);
    // Words alike but for their place go into one node, laid out from the first of them.
    using Key = std::tuple<QString, long long, long long, long long, long long, std::uint32_t>;
    std::map<Key, WordsNode*> alike;
    QTextOption option;
    option.setWrapMode(QTextOption::NoWrap);
    const auto write = [&](const TextPiece& piece, const std::uint32_t color, QSGNode& parent, std::vector<WordsNode*>& groups) {
        const auto round = [](const double v) { return std::llround(v * 1e7); };
        const auto& placed = piece.placed;
        const auto across = placed.u.x * placed.v.y - placed.u.y * placed.v.x;
        if (std::abs(across) < 1e-18) return;
        auto*& group = alike[{piece.font.key(), round(placed.u.x), round(placed.u.y), round(placed.v.x), round(placed.v.y), color}];
        if (!group) {
            group = new WordsNode;
            group->placed = placed;
            group->height = length(placed.v) * kPiecePixels * 0.7;
            group->shown = new QSGOpacityNode;
            group->text = window()->createTextNode();
            group->text->setColor(QColor(static_cast<int>(color & 0xFF), static_cast<int>(color >> 8 & 0xFF), static_cast<int>(color >> 16 & 0xFF)));
            group->shown->appendChildNode(group->text);
            group->appendChildNode(group->shown);
            parent.appendChildNode(group);
            groups.push_back(group);
        }
        // Where this one starts, in the first one's font pixels.
        const auto d = placed.origin - group->placed.origin;
        const auto x = cross(d, placed.v) / across;
        const auto y = cross(placed.u, d) / across;
        QTextLayout layout(piece.text, piece.font);
        layout.setTextOption(option);
        layout.beginLayout();
        auto line = layout.createLine();
        line.setLineWidth(1e7);
        layout.endLayout();
        group->text->addTextLayout({x, y - line.ascent()}, &layout);
    };
    const auto clear = [&](std::vector<WordsNode*>& groups) {
        for (auto* group : groups) delete group;
        groups.clear();
        alike.clear();
    };
    if (std::exchange(wordsDirty_, false)) {
        clear(node->groups);
        for (const auto& words : scene_->words) {
            const auto& item = scene_->scene.items[words.item];
            if (sheet_->shown().has(item)) write(words.piece, colorOf(item.color), node->words, node->groups);
        }
    }
    if (notes) {
        clear(node->noteGroups);
        for (auto* mesh : node->noteMeshes) delete mesh;
        node->noteMeshes.clear();
        NoteMeshOptions options;
        options.origin = {(scene_->scene.box.minX + scene_->scene.box.maxX) / 2, (scene_->scene.box.minY + scene_->scene.box.maxY) / 2};
        options.color = [this](const Color& color) { return colorOf(color); };
        const auto& edit = sheet_->edit();
        const auto shown = edit.notesShown();
        for (std::size_t from = 0; from < shown.size();) {
            auto to = from + 1;
            while (to < shown.size() && !shown[to].filled) ++to;
            const std::vector<Note> layer(shown.begin() + static_cast<std::ptrdiff_t>(from), shown.begin() + static_cast<std::ptrdiff_t>(to));
            auto* mesh = new MeshNode;
            mesh->setMesh(noteMesh(layer, edit.style(), options));
            node->notes.appendChildNode(mesh);
            node->noteMeshes.push_back(mesh);
            alike.clear();
            for (const auto& note : layer) {
                const auto ink = inkOf(note);
                // On a fill of its own a colour is seen as it is.
                const auto color = note.filled && ink.kind == Color::Kind::Rgb ? 0xFF000000u | (ink.rgb & 0xFF) << 16 | (ink.rgb & 0xFF00) | (ink.rgb >> 16 & 0xFF) : colorOf(ink);
                for (const auto& label : shapeOf(note, edit.style()).labels) write(notePiece(label), color, node->notes, node->noteGroups);
            }
            from = to;
        }
    }
    for (auto* mesh : node->noteMeshes) mesh->place(place, scale_);
    for (const auto* groups : {&node->groups, &node->noteGroups}) {
        for (auto* group : *groups) {
            group->shown->setOpacity(group->height * scale_ >= kSmallestText ? 1 : 0);
            const auto at = screenAt(group->placed.origin);
            const auto& u = group->placed.u;
            const auto& v = group->placed.v;
            const auto s = static_cast<float>(scale_);
            group->setMatrix(QMatrix4x4(static_cast<float>(u.x) * s, static_cast<float>(v.x) * s, 0, static_cast<float>(at.x()),
                                        -static_cast<float>(u.y) * s, -static_cast<float>(v.y) * s, 0, static_cast<float>(at.y()), 0, 0, 1, 0, 0, 0, 0, 1));
        }
    }
    if (whole_ && !drawn_) {
        drawn_ = true;
        QMetaObject::invokeMethod(this, &SheetView::drawnChanged, Qt::QueuedConnection);
    }
    return node;
}

// --- the pointer ------------------------------------------------------------------------------

void SheetView::mousePressEvent(QMouseEvent* event)
{
    const auto typing = editing() && !sheet_->edit().typing().isEmpty();
    forceActiveFocus(Qt::MouseFocusReason);
    pressed_ = event->button();
    pressedAt_ = lastAt_ = event->position();
    dragged_ = false;
    if (pressed_ == Qt::MiddleButton) setCursor(Qt::ClosedHandCursor);
    // As in CAD, the other button ends a line.
    if (pressed_ == Qt::RightButton && editing()) sheet_->edit().finishLine();
    if (pressed_ == Qt::LeftButton && editing() && scale_ > 0) {
        if (typing) {
            // A click beside text being typed only finishes it.
            sheet_->edit().settleTyping();
            pressed_ = Qt::NoButton;
        } else {
            sheet_->edit().press(pointerAt(event->position(), event->modifiers()));
            showCursor();
        }
    }
    event->accept();
}

void SheetView::mouseDoubleClickEvent(QMouseEvent* event)
{
    twice_ = true;
    mousePressEvent(event);
    twice_ = false;
}

void SheetView::mouseMoveEvent(QMouseEvent* event)
{
    const auto at = event->position();
    // A fingertip wanders further than a mouse before it means to drag, and has no middle
    // button to pan with.
    const auto touch = event->device() && event->device()->type() == QInputDevice::DeviceType::TouchScreen;
    if (QLineF(at, pressedAt_).length() > (touch ? 10 : 3)) dragged_ = true;
    if (pressed_ == Qt::LeftButton && editing() && scale_ > 0) {
        sheet_->edit().move(pointerAt(at, event->modifiers()), true);
        showCursor();
    }
    else if (dragged_ && (pressed_ == Qt::MiddleButton || touch)) panBy(at - lastAt_);
    lastAt_ = at;
}

void SheetView::mouseReleaseEvent(QMouseEvent* event)
{
    if (pressed_ == Qt::MiddleButton) showCursor();
    if (pressed_ == Qt::LeftButton && editing()) {
        if (scale_ > 0) sheet_->edit().release(pointerAt(event->position(), event->modifiers()));
        showCursor();
    } else if (pressed_ == Qt::LeftButton && !dragged_ && measuring_ && sheet_ && scale_ > 0) {
        const auto adds = event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier);
        sheet_->measure().clickAt(drawingAt(event->position()), kReach / scale_, adds != 0);
    }
    pressed_ = Qt::NoButton;
}

void SheetView::mouseUngrabEvent()
{
    if (pressed_ == Qt::MiddleButton) showCursor();
    pressed_ = Qt::NoButton;
}

void SheetView::hoverMoveEvent(QHoverEvent* event)
{
    if (editing() && scale_ > 0 && pressed_ == Qt::NoButton) {
        sheet_->edit().move(pointerAt(event->position(), event->modifiers()), false);
        showCursor();
    }
    else if (measuring_ && sheet_ && scale_ > 0 && pressed_ == Qt::NoButton) sheet_->measure().hoverAt(drawingAt(event->position()), kReach / scale_);
}

void SheetView::hoverLeaveEvent(QHoverEvent*)
{
    if (!sheet_) return;
    sheet_->measure().hoverNothing();
    sheet_->edit().leave();
}

// The same rules as the 3D view's (PointerInputRouter.qml says why): a wheel zooms, two fingers
// on a trackpad pan, and either with Ctrl or Command zooms.
void SheetView::wheelEvent(QWheelEvent* event)
{
    const auto angle = event->angleDelta();
    const auto pixels = event->pixelDelta();
    const auto wheel = angle.x() == 0 && angle.y() != 0 && angle.y() % 120 == 0;
    const auto trackpad = event->device() && event->device()->type() == QInputDevice::DeviceType::TouchPad;
    const auto pans = !(event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier))
        && (trackpad || (!wheel && (!pixels.isNull() || angle.x() != 0 || angle.y() != 0)));
    if (pans) panBy(pixels.isNull() ? QPointF(angle) * 0.5 : QPointF(pixels));
    else zoomAt(event->position(), std::pow(1.2, (angle.y() != 0 ? angle.y() : pixels.y()) / 120.0));
    event->accept();
}

bool SheetView::event(QEvent* event)
{
    if (event->type() == QEvent::NativeGesture) {
        const auto* gesture = static_cast<QNativeGestureEvent*>(event);
        if (gesture->gestureType() == Qt::ZoomNativeGesture) {
            zoomAt(gesture->position(), 1 + gesture->value());
            event->accept();
            return true;
        }
    }
    return QQuickItem::event(event);
}

void SheetView::keyPressEvent(QKeyEvent* event)
{
    const auto step = QPointF(width(), height()) * 0.1;
    if (editing()) {
        if (event->key() == Qt::Key_Escape) {
            sheet_->edit().stepBack();
            event->accept();
            return;
        }
        if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && sheet_->edit().finishLine()) {
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
            sheet_->edit().removeSelection();
            event->accept();
            return;
        }
        if (event->matches(QKeySequence::SelectAll)) {
            sheet_->edit().selectAll();
            event->accept();
            return;
        }
    }
    switch (event->key()) {
    case Qt::Key_Escape:
        if (!sheet_ || !measuring_) break;
        if (sheet_->measure().picks().empty()) emit measuringDone();
        else sheet_->measure().clearPicks();
        break;
    case Qt::Key_F:
    case Qt::Key_Home: fit(); break;
    case Qt::Key_Plus:
    case Qt::Key_Equal: zoomBy(1.25); break;
    case Qt::Key_Minus: zoomBy(0.8); break;
    case Qt::Key_PageDown: emit pageStepRequested(1); break;
    case Qt::Key_PageUp: emit pageStepRequested(-1); break;
    case Qt::Key_Left: panBy({step.x(), 0}); break;
    case Qt::Key_Right: panBy({-step.x(), 0}); break;
    case Qt::Key_Up: panBy({0, step.y()}); break;
    case Qt::Key_Down: panBy({0, -step.y()}); break;
    default: event->ignore(); return;
    }
    event->accept();
}

} // namespace loupe::app::sheet
