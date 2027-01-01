#include "app/sheet/SheetView.h"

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
        appendChildNode(&marks);
        for (QSGNode* node : {static_cast<QSGNode*>(&whole), static_cast<QSGNode*>(&detail), static_cast<QSGNode*>(&words), static_cast<QSGNode*>(&marks)})
            node->setFlag(QSGNode::OwnedByParent, false);
    }
    ~SheetNode() override { removeAllChildNodes(); }
    MeshNode whole;
    MeshNode detail;
    QSGNode words;
    MeshNode marks;
    std::vector<WordsNode*> groups;
};

// --- the view ---------------------------------------------------------------------------------

SheetView::SheetView(QQuickItem* parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents);
    setFlag(ItemIsFocusScope, false);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::MiddleButton);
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
    if (sheet_) disconnect(sheet_, nullptr, this, nullptr);
    sheet_ = controller;
    if (sheet_) {
        connect(sheet_, &SheetController::pageChanged, this, &SheetView::showPage);
        connect(sheet_, &SheetController::shownChanged, this, &SheetView::rebuild);
        connect(sheet_, &SheetController::marksChanged, this, [this] {
            marksDirty_ = true;
            emit markPositionChanged();
            update();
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
    wholeDirty_ = detailDirty_ = wordsDirty_ = marksDirty_ = true;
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
    marksDirty_ = true; // their sizes are in pixels
    detailTimer_.start();
    emit markPositionChanged();
    update();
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
    const auto& marks = sheet_->marks();
    const auto& m = marks.measurement;
    if (m.valid) {
        if (m.mark == Measurement::Mark::Angle) return screenAt(m.corner);
        if (m.mark == Measurement::Mark::Distance || m.mark == Measurement::Mark::Radius) return screenAt((m.from + m.to) * 0.5);
        return screenAt(m.mark == Measurement::Mark::Label ? m.from : marks.picks.back().at);
    }
    if (marks.region.closed && !marks.region.loops.empty()) {
        Box box;
        for (const auto& p : marks.region.loops.front()) box.add(p);
        return screenAt({(box.minX + box.maxX) / 2, (box.minY + box.maxY) / 2});
    }
    if (!marks.picks.empty()) return screenAt(marks.picks.back().at);
    return {};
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
    wordsDirty_ = true;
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
    const auto& marks = sheet_->marks();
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
    const auto outline = [&](const Target& target, const double pixels, const std::uint32_t color) {
        if (target.kind == Target::Kind::Point || target.kind == Target::Kind::None) return;
        std::vector<Vec> points;
        flatten(scene, scene.prims[target.prim], 0.2 / scale_, points);
        // Only the part that shows, when far zoomed in on something large.
        if (points.size() < 20'000) path(points, pixels, color);
    };

    const auto solid = pack(measureColor_, 1);
    const auto& region = marks.region;
    if (region.closed) {
        std::vector<Vec> triangles;
        triangulate(region.loops, triangles);
        for (const auto& p : triangles) {
            const auto [x, y] = local(p);
            mesh.triangles.push_back(static_cast<std::uint32_t>(mesh.corners.size()));
            mesh.corners.push_back({x, y, 0, 0, 0, 0, 0, 0, pack(measureColor_, 0.18)});
        }
        for (auto loop : region.loops) {
            if (!loop.empty()) loop.push_back(loop.front());
            path(loop, 2, solid);
        }
    } else {
        for (const auto& [from, to] : region.gaps) {
            line(from, to, 2, solid);
            ring((from + to) * 0.5, std::max(9.0, length(to - from) * scale_ / 2 + 5), 2, solid);
        }
    }
    if (marks.hover) {
        const auto color = pack(accent_, 0.55);
        if (marks.hover->kind == Target::Kind::Point) ring(marks.hover->at, marks.snap == SnapKind::Centre ? 7 : 5, 2, pack(accent_, 1));
        else outline(*marks.hover, 4, color);
    }
    for (const auto& pick : marks.picks) {
        outline(pick, 3, solid);
        if (pick.kind == Target::Kind::Point) disc(pick.at, 4, solid);
    }
    const auto& m = marks.measurement;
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
        auto sweep = std::atan2(cross(one, other), dot(one, other));
        std::vector<Vec> points;
        for (int i = 0; i <= 24; ++i) points.push_back(m.corner + Vec{std::cos(start + sweep * i / 24), std::sin(start + sweep * i / 24)} * radius);
        path(points, 1.5, solid);
        line(m.corner, m.corner + one * (radius * 1.25), 1, solid);
        line(m.corner, m.corner + other * (radius * 1.25), 1, solid);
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
        wholeDirty_ = detailDirty_ = wordsDirty_ = marksDirty_ = true;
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

    if (std::exchange(wordsDirty_, false)) {
        for (auto* group : node->groups) delete group;
        node->groups.clear();
        using Key = std::tuple<QString, long long, long long, long long, long long, std::uint32_t>;
        std::map<Key, WordsNode*> groups;
        const auto round = [](const double v) { return std::llround(v * 1e7); };
        QTextOption option;
        option.setWrapMode(QTextOption::NoWrap);
        for (const auto& words : scene_->words) {
            const auto& item = scene_->scene.items[words.item];
            if (!sheet_->shown().has(item)) continue;
            const auto& placed = words.piece.placed;
            const auto across = placed.u.x * placed.v.y - placed.u.y * placed.v.x;
            if (std::abs(across) < 1e-18) continue;
            const auto color = colorOf(item.color);
            auto*& group = groups[{words.piece.font.key(), round(placed.u.x), round(placed.u.y), round(placed.v.x), round(placed.v.y), color}];
            if (!group) {
                group = new WordsNode;
                group->placed = placed;
                group->height = length(placed.v) * kPiecePixels * 0.7;
                group->shown = new QSGOpacityNode;
                group->text = window()->createTextNode();
                group->text->setColor(QColor(static_cast<int>(color & 0xFF), static_cast<int>(color >> 8 & 0xFF), static_cast<int>(color >> 16 & 0xFF)));
                group->shown->appendChildNode(group->text);
                group->appendChildNode(group->shown);
                node->words.appendChildNode(group);
                node->groups.push_back(group);
            }
            // Where this one starts, in the first one's font pixels.
            const auto d = placed.origin - group->placed.origin;
            const auto x = cross(d, placed.v) / across;
            const auto y = cross(placed.u, d) / across;
            QTextLayout layout(words.piece.text, words.piece.font);
            layout.setTextOption(option);
            layout.beginLayout();
            auto line = layout.createLine();
            line.setLineWidth(1e7);
            layout.endLayout();
            group->text->addTextLayout({x, y - line.ascent()}, &layout);
        }
    }
    for (auto* group : node->groups) {
        group->shown->setOpacity(group->height * scale_ >= kSmallestText ? 1 : 0);
        const auto at = screenAt(group->placed.origin);
        const auto& u = group->placed.u;
        const auto& v = group->placed.v;
        const auto s = static_cast<float>(scale_);
        group->setMatrix(QMatrix4x4(static_cast<float>(u.x) * s, static_cast<float>(v.x) * s, 0, static_cast<float>(at.x()),
                                    -static_cast<float>(u.y) * s, -static_cast<float>(v.y) * s, 0, static_cast<float>(at.y()), 0, 0, 1, 0, 0, 0, 0, 1));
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
    forceActiveFocus(Qt::MouseFocusReason);
    pressed_ = event->button();
    pressedAt_ = lastAt_ = event->position();
    dragged_ = false;
    if (pressed_ == Qt::MiddleButton) setCursor(Qt::ClosedHandCursor);
    event->accept();
}

void SheetView::mouseMoveEvent(QMouseEvent* event)
{
    const auto at = event->position();
    // A fingertip wanders further than a mouse before it means to drag, and has no middle
    // button to pan with.
    const auto touch = event->device() && event->device()->type() == QInputDevice::DeviceType::TouchScreen;
    if (QLineF(at, pressedAt_).length() > (touch ? 10 : 3)) dragged_ = true;
    if (dragged_ && (pressed_ == Qt::MiddleButton || touch)) panBy(at - lastAt_);
    lastAt_ = at;
}

void SheetView::mouseReleaseEvent(QMouseEvent* event)
{
    if (pressed_ == Qt::MiddleButton) unsetCursor();
    if (pressed_ == Qt::LeftButton && !dragged_ && sheet_ && scale_ > 0) sheet_->clickAt(drawingAt(event->position()), kReach / scale_);
    pressed_ = Qt::NoButton;
}

void SheetView::mouseUngrabEvent()
{
    if (pressed_ == Qt::MiddleButton) unsetCursor();
    pressed_ = Qt::NoButton;
}

void SheetView::hoverMoveEvent(QHoverEvent* event)
{
    if (sheet_ && scale_ > 0 && pressed_ == Qt::NoButton) sheet_->hoverAt(drawingAt(event->position()), kReach / scale_);
}

void SheetView::hoverLeaveEvent(QHoverEvent*)
{
    if (sheet_) sheet_->hoverNothing();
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
    switch (event->key()) {
    case Qt::Key_Escape:
        if (sheet_) sheet_->clearMeasurement();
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
