#include "app/sheet/SheetEdit.h"

#include "app/sheet/SheetText.h"

#include <QFontDatabase>
#include <QJsonArray>
#include <QLocale>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>

namespace loupe::app::sheet {
namespace {

using namespace loupe::sheet;

constexpr std::size_t kMostSteps = 200;

const QString kSelect = QStringLiteral("select");

std::optional<Note::Kind> kindOf(const QString& tool)
{
    if (tool == QStringLiteral("dimension")) return Note::Kind::Dimension;
    if (tool == QStringLiteral("text")) return Note::Kind::Text;
    if (tool == QStringLiteral("arrow")) return Note::Kind::Arrow;
    if (tool == QStringLiteral("line")) return Note::Kind::Line;
    if (tool == QStringLiteral("rectangle")) return Note::Kind::Rectangle;
    if (tool == QStringLiteral("circle")) return Note::Kind::Circle;
    return std::nullopt;
}

QString nameOf(const Color& color)
{
    return color.kind == Color::Kind::Rgb ? QStringLiteral("#%1").arg(color.rgb, 6, 16, QLatin1Char('0')).toUpper() : QStringLiteral("ink");
}
Color colorFrom(const QString& name)
{
    bool ok = false;
    const auto rgb = name.startsWith(QLatin1Char('#')) ? name.mid(1).toUInt(&ok, 16) : 0u;
    return ok ? Color{Color::Kind::Rgb, rgb & 0xFFFFFFu} : Color{Color::Kind::Foreground, 0};
}

// The size the drawing's own words have, or one that suits a drawing without any.
double wordsHeight(const Scene& scene)
{
    std::vector<double> heights;
    for (const auto& item : scene.items)
        for (auto p = item.first; p < item.first + item.count; ++p)
            if (scene.prims[p].kind == Prim::Kind::Text) {
                const auto& text = scene.texts[scene.prims[p].index];
                if (const auto height = text.height * length(text.frame.v); height > 0) heights.push_back(height);
            }
    const auto across = std::max(scene.box.width(), scene.box.height());
    auto height = across > 0 ? across / 90 : 2.5;
    // One or two words say little about the drawing.
    if (heights.size() > 3) {
        const auto middle = heights.begin() + static_cast<std::ptrdiff_t>(heights.size() / 2);
        std::nth_element(heights.begin(), middle, heights.end());
        // Not out of proportion to the page, whatever one stray text is.
        height = std::clamp(*middle, height / 3.5, height * 4);
    }
    const auto step = std::pow(10.0, std::floor(std::log10(height)) - 1);
    return std::round(height / step) * step;
}

std::vector<std::pair<Vec, SnapKind>> pointsOf(const Note& note)
{
    std::vector<std::pair<Vec, SnapKind>> points;
    switch (note.kind) {
    case Note::Kind::Arrow:
    case Note::Kind::Line: {
        const auto nodes = nodesOf(note);
        for (std::size_t n = 0; n < nodes.size(); ++n) {
            points.emplace_back(nodes[n].at, SnapKind::End);
            if (n > 0) points.emplace_back(pointOn(nodes[n - 1], nodes[n], 0.5), SnapKind::Middle);
        }
        break;
    }
    case Note::Kind::Rectangle: {
        const auto frame = frameOf(note, {});
        for (const auto x : {-1.0, 0.0, 1.0})
            for (const auto y : {-1.0, 0.0, 1.0}) points.emplace_back(frame.at(x, y), x == 0 && y == 0 ? SnapKind::Centre : x == 0 || y == 0 ? SnapKind::Middle : SnapKind::End);
        break;
    }
    case Note::Kind::Circle: return {{note.a, SnapKind::Centre}};
    case Note::Kind::Text:
    case Note::Kind::Dimension: break;
    }
    return points;
}

template <typename T>
bool holds(const std::vector<T>& list, const T& value) { return std::find(list.begin(), list.end(), value) != list.end(); }

template <typename T>
void flip(std::vector<T>& list, const T& value)
{
    if (const auto it = std::find(list.begin(), list.end(), value); it != list.end()) list.erase(it);
    else list.push_back(value);
}

// Which way a dimension between two points measures, from where its line is put: beside them,
// how high; above or below them, how wide; off a corner, straight across.
Note::Measure measureFor(const Vec a, const Vec b, const Vec c)
{
    const auto wide = std::abs(b.x - a.x);
    const auto high = std::abs(b.y - a.y);
    const auto slack = 1e-6 * (wide + high);
    if (high <= slack) return Note::Measure::Horizontal;
    if (wide <= slack) return Note::Measure::Vertical;
    const auto within = [](const double v, const double p, const double q) { return v >= std::min(p, q) && v <= std::max(p, q); };
    const auto x = within(c.x, a.x, b.x);
    const auto y = within(c.y, a.y, b.y);
    if (x && !y) return Note::Measure::Horizontal;
    if (y && !x) return Note::Measure::Vertical;
    return Note::Measure::Aligned;
}

// All the way round, in one piece or several: a diameter, not a radius.
bool wholeCircle(const Scene& scene, const Shown& shown, const Target& arc)
{
    const auto near = 1e-5 * arc.radius;
    Box around;
    around.add(arc.centre);
    around = around.grown(arc.radius);
    double sweep = 0;
    for (const auto& item : scene.items) {
        if (!shown.has(item) || !item.box.intersects(around)) continue;
        for (auto p = item.first; p < item.first + item.count; ++p) {
            const auto& prim = scene.prims[p];
            if (prim.kind == Prim::Kind::Arc && length(prim.a - arc.centre) <= near && std::abs(length(primStart(scene, prim) - prim.a) - arc.radius) <= near) sweep += std::abs(prim.sweep);
        }
    }
    return sweep >= 2 * std::numbers::pi - 1e-6;
}

bool isLine(const Note::Kind kind) { return kind == Note::Kind::Line || kind == Note::Kind::Arrow; }
bool isBox(const Note::Kind kind) { return kind == Note::Kind::Rectangle || kind == Note::Kind::Circle; }
bool hasWords(const Note::Kind kind) { return kind == Note::Kind::Text || kind == Note::Kind::Arrow || kind == Note::Kind::Dimension; }

// Up in the drawing, for what lies along `along`.
Vec up(const Vec along) { return {-along.y, along.x}; }
constexpr std::array<Vec, 4> kCorners{Vec{-1, 1}, Vec{1, 1}, Vec{1, -1}, Vec{-1, -1}};
constexpr std::array<Vec, 4> kSides{Vec{0, 1}, Vec{1, 0}, Vec{0, -1}, Vec{-1, 0}};

constexpr std::array<const char*, 9> kEnds{"", "none", "arrow", "open", "dot", "ring", "square", "diamond", "bar"};
bool isSize(const QString& key) { return key == QStringLiteral("width") || key == QStringLiteral("height") || key == QStringLiteral("diameter") || key == QStringLiteral("length"); }
QString nameOf(const Note::End end) { return QString::fromLatin1(kEnds[static_cast<std::size_t>(end)]); }
// 0 for one it does not know.
double millimetresIn(const QString& unit)
{
    return unit == QStringLiteral("mm") ? 1 : unit == QStringLiteral("cm") ? 10 : unit == QStringLiteral("m") ? 1000 : unit == QStringLiteral("in") ? 25.4
         : unit == QStringLiteral("ft") ? 304.8 : unit == QStringLiteral("pt") ? 25.4 / 72 : unit == QStringLiteral("µm") ? 0.001 : 0;
}
Note::End endFrom(const QString& name)
{
    const auto it = std::find_if(kEnds.begin(), kEnds.end(), [&](const char* end) { return name == QLatin1String(end); });
    return it == kEnds.end() ? Note::End::Usual : static_cast<Note::End>(it - kEnds.begin());
}

// Three digits are as many as anyone sets by hand.
double rounded(const double value)
{
    if (!(value > 0)) return value;
    const auto step = std::pow(10.0, std::floor(std::log10(value)) - 2);
    return std::round(value / step) * step;
}

} // namespace

Note SheetEdit::usual(const Note::Kind kind)
{
    Note note;
    note.kind = kind;
    note.color = {Color::Kind::Foreground, 0};
    note.outlined = isBox(kind);
    return note;
}

SheetEdit::SheetEdit(QObject* parent)
    : QObject(parent)
{
    style_.width = [](const std::string& text, const loupe::sheet::NoteFont& font) { return noteWidth(text, font); };
    for (std::size_t kind = 0; kind < likes_.size(); ++kind) likes_[kind] = usual(static_cast<Note::Kind>(kind));
}

void SheetEdit::setDecimals(const int decimals)
{
    if (style_.decimals == decimals) return;
    style_.decimals = decimals;
    emit drawingChanged();
}

void SheetEdit::setUnit(const QString& unit, const double millimetres)
{
    unit_ = unit;
    millimetres_ = millimetres;
    emit lookChanged();
    emit drawingChanged();
}

void SheetEdit::setSizeUnit(const QString& unit)
{
    const auto next = unit == unit_ || millimetresIn(unit) <= 0 ? QString() : unit;
    if (next == sizeUnit_) return;
    sizeUnit_ = next;
    emit lookChanged();
    emit drawingChanged();
}

QStringList SheetEdit::sizeUnits() const
{
    QStringList units{QStringLiteral("mm"), QStringLiteral("in"), QStringLiteral("pt")};
    if (!units.contains(unit_)) units.prepend(unit_);
    return units;
}

double SheetEdit::perSizeUnit() const { return sizeUnit_.isEmpty() ? 1 : millimetresIn(sizeUnit_) / millimetres_; }

QString SheetEdit::sizeText(const double value, const bool exact) const
{
    const auto shown = value / perSizeUnit();
    if (!std::isfinite(shown)) return {};
    // Six digits at most, and none finer than anyone reads in that unit; more only where there
    // would be nothing left of it.
    const auto unit = sizeUnit();
    const auto before = shown == 0 ? 0 : static_cast<int>(std::floor(std::log10(std::abs(shown)))) + 1;
    const auto finest = unit == QStringLiteral("pt") || unit == QStringLiteral("µm") ? 2 : unit == QStringLiteral("mm") ? 3 : 4;
    const auto places = exact ? 6 : before < 2 - finest ? 2 - before : std::clamp(6 - before, 0, finest);
    auto text = QLocale::c().toString(shown, 'f', std::min(places, 12));
    text.remove(QLatin1Char(','));
    if (text.contains(QLatin1Char('.'))) {
        while (text.endsWith(QLatin1Char('0'))) text.chop(1);
        if (text.endsWith(QLatin1Char('.'))) text.chop(1);
    }
    if (text.startsWith(QStringLiteral("0."))) text.remove(0, 1);
    return text;
}

void SheetEdit::setSize(const QString& key, const QString& typed)
{
    static const QRegularExpression form(QStringLiteral(R"(^\s*(\d*[.,]?\d*)(?:\s*/\s*(\d+(?:[.,]\d+)?))?\s*(\D*?)\s*$)"));
    const auto match = form.match(typed);
    if (!match.hasMatch() || !isSize(key)) return;
    const auto number = [&](const int part) { return match.captured(part).replace(QLatin1Char(','), QLatin1Char('.')).toDouble(); };
    auto value = number(1);
    if (match.hasCaptured(2)) value = number(2) > 0 ? value / number(2) : 0;
    auto unit = match.captured(3).toLower();
    if (unit == QStringLiteral("\"")) unit = QStringLiteral("in");
    if (unit.isEmpty() || unit == sizeUnit()) value *= perSizeUnit();
    else if (unit == unit_) {} // as it is
    else if (const auto millimetres = millimetresIn(unit); millimetres > 0) value *= millimetres / millimetres_;
    else return;
    set(key, value);
}

QVariantMap SheetEdit::measures() const
{
    if (!active_ || !scene_ || typed_ || showOriginal_ || band_) return {};
    std::optional<Note> shape;
    if (draft_ && isBox(draft_->kind)) shape = draft_;
    else if (!draft_) {
        shape = gripped();
        if (!shape && hoveredNote_ && selectedNotes_.empty())
            if (const auto* one = note(*hoveredNote_)) shape = *one;
    }
    if (!shape) return {};
    const auto size = sizeOf(*shape, scaleAt(*scene_, middleOf(*shape)));
    if (!size.any()) return {};
    const auto text = size.diameter > 0 ? QStringLiteral("Ø ") + sizeText(size.diameter) : size.length > 0 ? sizeText(size.length) : sizeText(size.width) + QStringLiteral(" × ") + sizeText(size.height);
    // Under the lowest of it.
    Vec at = middleOf(*shape);
    if (hasFrame(*shape)) {
        const auto frame = frameOf(*shape, style_);
        for (const auto& c : kCorners) at.y = std::min(at.y, frame.at(c.x, c.y).y);
    } else {
        at.y = std::min(shape->a.y, shape->b.y);
    }
    return {{QStringLiteral("text"), text + QLatin1Char(' ') + sizeUnit()}, {QStringLiteral("x"), at.x}, {QStringLiteral("y"), at.y}};
}

void SheetEdit::rescale(const double from, const double to)
{
    if (!scene_) return;
    for (auto& note : now_.notes)
        if (note.page == scene_->page && std::abs(note.scale - from) <= 1e-9 * from) note.scale = to;
    emit drawingChanged();
}

void SheetEdit::setPage(std::shared_ptr<const Scene> scene, Shown* shown)
{
    finishLine();
    dropDraft();
    settleTyping();
    select({}, {});
    scene_ = std::move(scene);
    shown_ = shown;
    leave();
    if (scene_) {
        baseSize_ = wordsHeight(*scene_);
        sizeLikes();
    }
    show();
}

void SheetEdit::sizeLikes()
{
    for (auto& note : likes_) note.size = baseSize_ * sizeFactor_;
    emit lookChanged();
}

void SheetEdit::forgetAll()
{
    if (std::exchange(typed_, std::nullopt)) emit typingChanged();
    now_ = {};
    drawnOn_ = -1;
    undo_.clear();
    redo_.clear();
    showOriginal_ = false;
    setPage(nullptr, nullptr);
    setActive(false);
    emit changed();
}

// Hands the file's entities that are shown to the view, which draws and picks only those.
void SheetEdit::show()
{
    if (!shown_ || !scene_) return;
    auto flags = showOriginal_ ? std::vector<char>{} : removedFlags();
    if (flags == shown_->removed) return;
    shown_->removed = std::move(flags);
    emit removedChanged();
}

std::vector<char> SheetEdit::removedFlags() const { return scene_ ? removedWith(*scene_->document, now_.layers, now_.removed) : std::vector<char>{}; }

// --- layers -------------------------------------------------------------------------------------

std::vector<LayerEdit> SheetEdit::layers() const
{
    if (!now_.layers.layers.empty() || !scene_) return now_.layers.layers;
    std::vector<LayerEdit> result;
    for (const auto& layer : scene_->document->layers) result.push_back({{}, layer.color, layer.linetype, false});
    return result;
}

void SheetEdit::setLayers(std::vector<LayerEdit> layers)
{
    if (!scene_) return;
    finishLine();
    settleTyping();
    auto next = now_;
    next.layers.layers = std::move(layers);
    // None when they are as the file has them.
    const auto& file = scene_->document->layers;
    const auto& now = next.layers.layers;
    if (now.size() == file.size() && std::equal(now.begin(), now.end(), file.begin(), [](const LayerEdit& a, const loupe::sheet::Layer& b) { return a == LayerEdit{{}, b.color, b.linetype, false}; }))
        next.layers.layers.clear();
    commit(std::move(next));
}

void SheetEdit::removeLayers(const std::vector<std::uint32_t>& gone)
{
    if (!scene_ || gone.empty()) return;
    finishLine();
    settleTyping();
    auto next = now_;
    next.layers.layers = layers();
    for (const auto layer : gone)
        if (layer > 0 && layer < next.layers.layers.size()) next.layers.layers[layer].removed = true;
    std::erase_if(next.notes, [&](const Note& n) { return n.layer > 0 && holds(gone, static_cast<std::uint32_t>(n.layer)); });
    select({}, {});
    leave();
    commit(std::move(next));
}

void SheetEdit::moveSelectionTo(const std::uint32_t layer)
{
    if (!scene_ || selectedCount() == 0 || layer >= layers().size()) return;
    settleTyping();
    auto next = now_;
    for (auto& note : next.notes)
        if (holds(selectedNotes_, note.id)) note.layer = static_cast<std::int32_t>(layer);
    for (const auto entity : selectedEntities_) {
        if (scene_->document->entities[entity].layer == layer) next.layers.moved.erase(entity);
        else next.layers.moved[entity] = layer;
    }
    commit(std::move(next));
}

void SheetEdit::selectLayer(const std::uint32_t layer)
{
    if (!scene_ || !shown_) return;
    setTool(kSelect);
    std::vector<std::uint32_t> notes;
    for (const auto& note : now_.notes)
        if (note.page == scene_->page && note.layer == static_cast<std::int32_t>(layer) && visible(note)) notes.push_back(note.id);
    std::vector<std::uint32_t> entities;
    for (const auto& item : scene_->items)
        if (item.layer == layer && item.view < 0 && shown_->has(item)) entities.push_back(item.entity);
    std::sort(entities.begin(), entities.end());
    entities.erase(std::unique(entities.begin(), entities.end()), entities.end());
    select(std::move(notes), std::move(entities));
}

int SheetEdit::drawnOn() const
{
    const auto now = layers();
    return drawnOn_ >= 0 && drawnOn_ < static_cast<int>(now.size()) && !now[static_cast<std::size_t>(drawnOn_)].removed ? drawnOn_ : -1;
}

void SheetEdit::setDrawnOn(const int layer)
{
    if (drawnOn_ == layer) return;
    drawnOn_ = layer;
    emit changed();
}

bool SheetEdit::visible(const Note& note) const
{
    if (note.layer < 0 || !shown_) return true;
    const auto layer = static_cast<std::size_t>(note.layer);
    return layer >= shown_->layers.size() || shown_->layers[layer] != 0;
}

std::vector<Note> SheetEdit::notesOf(const std::size_t page) const
{
    std::vector<Note> result;
    if (!scene_) return result;
    for (const auto& note : now_.notes)
        if (note.page == page && visible(note)) result.push_back(onLayer(note, *scene_->document, now_.layers));
    return result;
}

void SheetEdit::commit(State next)
{
    if (next.notes == now_.notes && next.removed == now_.removed && next.layers == now_.layers) return;
    undo_.push_back(std::move(now_));
    if (undo_.size() > kMostSteps) undo_.erase(undo_.begin());
    redo_.clear();
    now_ = std::move(next);
    if (showOriginal_) showOriginal_ = false;
    lastKey_.clear();
    show();
    emit changed();
    emit lookChanged();
    emit drawingChanged();
}

void SheetEdit::undo()
{
    // Of a line being built, its last point.
    if (!nodes_.empty()) {
        nodes_.pop_back();
        if (nodes_.empty()) dropDraft();
        else showLine(pressedAt_);
        emit changed();
        emit stepChanged();
        return;
    }
    dropDraft();
    settleTyping();
    if (undo_.empty()) return;
    redo_.push_back(std::move(now_));
    now_ = std::move(undo_.back());
    undo_.pop_back();
    auto left = selectedNotes_;
    std::erase_if(left, [this](const std::uint32_t id) { return note(id) == nullptr; });
    select(std::move(left), {});
    show();
    emit changed();
    emit lookChanged();
    emit drawingChanged();
}

void SheetEdit::redo()
{
    dropDraft();
    settleTyping();
    if (redo_.empty()) return;
    undo_.push_back(std::move(now_));
    now_ = std::move(redo_.back());
    redo_.pop_back();
    auto left = selectedNotes_;
    std::erase_if(left, [this](const std::uint32_t id) { return note(id) == nullptr; });
    select(std::move(left), {});
    show();
    emit changed();
    emit lookChanged();
    emit drawingChanged();
}

void SheetEdit::setShowOriginal(const bool original)
{
    if (showOriginal_ == original) return;
    dropDraft();
    settleTyping();
    select({}, {});
    showOriginal_ = original;
    show();
    emit changed();
    emit drawingChanged();
}

// --- tools ------------------------------------------------------------------------------------

void SheetEdit::setActive(const bool active)
{
    if (active_ == active) return;
    finishLine();
    dropDraft();
    settleTyping();
    select({}, {});
    leave();
    active_ = active;
    tool_ = kSelect;
    if (!active) setShowOriginal(false);
    emit toolChanged();
    emit lookChanged();
    emit stepChanged();
}

void SheetEdit::setTool(const QString& tool)
{
    if (tool != kSelect && !kindOf(tool)) return;
    finishLine();
    dropDraft();
    settleTyping();
    if (tool != kSelect) {
        select({}, {});
        setShowOriginal(false);
    }
    leave();
    if (tool_ == tool) return;
    tool_ = tool;
    emit toolChanged();
    emit lookChanged();
    emit stepChanged();
}

QString SheetEdit::hint() const
{
    if (typed_) return tr("Type the text. Enter finishes, Shift+Enter starts a new line.");
    const auto kind = kindOf(tool_);
    if (!kind) {
        if (const auto one = gripped(); one && isLine(one->kind))
            return activeNode_ >= 0 ? tr("Drag its handles to shape the curve, Alt for one side only. Double-click makes it a corner or smooth, Delete removes it.")
                                    : tr("Drag a point to move it, or the middle of a side to bend it.");
        if (const auto one = gripped()) {
            if (one->kind == Note::Kind::Text) return tr("Drag a corner to make it larger, a side to wrap it, the round handle to turn it. Double-click changes the text.");
            if (one->kind == Note::Kind::Rectangle) return tr("Drag a corner or side to resize it, a dot inside to round its corners, the round handle to turn it.");
        }
        return selectedCount() > 0 ? tr("Delete removes it. Shift-click adds to the selection.") : tr("Click something, or drag a box around it. Double-click added text to change it.");
    }
    switch (*kind) {
    case Note::Kind::Dimension:
        return step_ == 0 ? tr("Click a line, a circle, or the first of two points.") : step_ == 1 ? tr("Click the second point.") : tr("Click where the dimension goes.");
    case Note::Kind::Text: return tr("Click where the text goes.");
    case Note::Kind::Arrow:
        return nodes_.empty() ? tr("Click what the arrow points at, or drag from it.") : tr("Click for each bend, drag for a curve. Double-click where its text goes. Shift keeps 45°.");
    case Note::Kind::Line: return nodes_.empty() ? tr("Click the first point, or drag a straight line.") : tr("Click for each bend, drag for a curve. Double-click ends the line. Shift keeps 45°.");
    case Note::Kind::Rectangle: return step_ == 0 ? tr("Click or drag from a corner.") : tr("Click the opposite corner. Shift makes it square.");
    case Note::Kind::Circle: return step_ == 0 ? tr("Click or drag from the centre.") : tr("Click a point on its edge.");
    }
    return {};
}

QStringList SheetEdit::colors() const
{
    return {QStringLiteral("ink"), QStringLiteral("#FF3B30"), QStringLiteral("#FF9500"), QStringLiteral("#28A745"), QStringLiteral("#007AFF"), QStringLiteral("#AF52DE"), QStringLiteral("#8E8E93")};
}

QStringList SheetEdit::fills() const
{
    return {QStringLiteral("#FFFFFF"), QStringLiteral("#FFE58A"), QStringLiteral("#FFD6D3"), QStringLiteral("#D3F0DA"), QStringLiteral("#D2E6FF"), QStringLiteral("#E9DAF7"), QStringLiteral("#E5E5EA"),
            QStringLiteral("#1D1D1F"), QStringLiteral("#FF9500"), QStringLiteral("#FF3B30"), QStringLiteral("#28A745"), QStringLiteral("#007AFF"), QStringLiteral("#AF52DE"), QStringLiteral("#8E8E93")};
}

// Those most drawings use first, then whatever else is installed.
QStringList SheetEdit::fonts() const
{
    static const auto all = [] {
        const auto installed = QFontDatabase::families();
        QStringList first;
        for (const auto* name : {"Arial", "Helvetica Neue", "SF Pro Text", "Segoe UI", "Calibri", "Verdana", "Times New Roman", "Georgia", "Courier New", "Menlo", "Consolas", "PingFang SC", "Microsoft YaHei", "SimSun"})
            if (installed.contains(QLatin1String(name))) first << QLatin1String(name);
        for (const auto& name : installed)
            if (!first.contains(name) && !name.startsWith(QLatin1Char('.')) && !name.startsWith(QLatin1Char('@')) && !QFontDatabase::isPrivateFamily(name)) first << name;
        return first;
    }();
    return all;
}

// What a change is for: the text being typed, else the selection, else what the tool adds next.
std::vector<const Note*> SheetEdit::subjects() const
{
    if (!active_) return {};
    if (typed_) return {&*typed_};
    std::vector<const Note*> list;
    for (const auto id : selectedNotes_)
        if (const auto* one = note(id)) list.push_back(one);
    if (list.empty())
        if (const auto kind = kindOf(tool_)) list.push_back(&like(*kind));
    return list;
}

QVariantMap SheetEdit::look() const
{
    const auto of = subjects();
    if (of.empty()) return {};
    const auto any = [&](const auto& has) { return std::any_of(of.begin(), of.end(), [&](const Note* n) { return has(n->kind); }); };
    const auto first = [&](const auto& has) -> const Note& {
        const auto it = std::find_if(of.begin(), of.end(), [&](const Note* n) { return has(n->kind); });
        return it == of.end() ? *of.front() : **it;
    };
    const auto text = [](const Note::Kind k) { return k == Note::Kind::Text; };
    const auto boxed = [](const Note::Kind k) { return k == Note::Kind::Text || isBox(k); };
    const auto filling = [&](const Note::Kind k) { return boxed(k) || k == Note::Kind::Arrow; };
    const auto inked = [](const Note::Kind k) { return !isBox(k); };
    const auto cornered = [](const Note::Kind k) { return k == Note::Kind::Text || k == Note::Kind::Rectangle; };
    const auto& word = first(hasWords);
    const auto& fill = first(filling);
    const auto& edge = first(boxed);
    const auto& box = first(cornered);
    const auto& line = first(isLine);
    const auto frame = hasFrame(box) ? frameOf(box, style_) : NoteFrame{};
    const auto placed = frame.width > 0 && box.id != 0 && !typed_;
    auto curved = curved_;
    if (isLine(line.kind) && line.path.size() > 2) {
        const auto n = activeNode_ >= 0 && activeNode_ < static_cast<int>(line.path.size()) ? line.path.begin() + activeNode_
                                                                                            : std::find_if(line.path.begin(), line.path.end(), [](const PathNode& node) { return node.curved(); });
        curved = n != line.path.end() && n->curved();
    }
    // Sizes to set, of one shape or of several that are alike.
    NoteSize size;
    if (scene_ && !typed_ && !selectedNotes_.empty() && selectedEntities_.empty() && std::all_of(of.begin(), of.end(), [&](const Note* n) { return n->kind == of.front()->kind; }))
        size = sizeOf(*of.front(), scaleAt(*scene_, middleOf(*of.front())));
    return {{QStringLiteral("width"), size.width}, {QStringLiteral("height"), size.height}, {QStringLiteral("diameter"), size.diameter}, {QStringLiteral("length"), size.length},
            {QStringLiteral("unit"), sizeUnit()}, {QStringLiteral("hasWords"), any(hasWords)}, {QStringLiteral("hasFill"), any(filling)}, {QStringLiteral("hasStroke"), any(boxed)}, {QStringLiteral("hasColor"), any(inked)},
            {QStringLiteral("hasAlign"), any(text)}, {QStringLiteral("hasCorner"), any(cornered)}, {QStringLiteral("hasTurn"), any(cornered) && placed}, {QStringLiteral("hasCurve"), any(isLine)},
            {QStringLiteral("hasOrder"), !selectedNotes_.empty() && !typed_},
            // A line's weight goes with its colour, a box's with its border.
            {QStringLiteral("hasLine"), any([](const Note::Kind k) { return isLine(k) || k == Note::Kind::Dimension; })},
            {QStringLiteral("color"), nameOf(first(inked).color)}, {QStringLiteral("ink"), nameOf(inkOf(first(inked)))},
            {QStringLiteral("fill"), fill.filled ? nameOf(fill.fill) : QStringLiteral("none")}, {QStringLiteral("fillOpacity"), fill.fillOpacity},
            {QStringLiteral("stroke"), !edge.outlined ? QStringLiteral("none") : nameOf(edge.kind == Note::Kind::Text ? edge.outline : edge.color)},
            {QStringLiteral("weight"), of.front()->weight}, {QStringLiteral("dashed"), of.front()->dashed},
            {QStringLiteral("size"), word.size}, {QStringLiteral("font"), QString::fromStdString(word.font.family)}, {QStringLiteral("bold"), word.font.bold}, {QStringLiteral("italic"), word.font.italic},
            {QStringLiteral("align"), static_cast<int>(first(text).align)}, {QStringLiteral("leading"), word.leading}, {QStringLiteral("margin"), word.margin},
            {QStringLiteral("corner"), placed ? cornerOf(box, frame) : std::max(0.0, box.corner)}, {QStringLiteral("cornerMost"), placed ? std::min(frame.width, frame.height) / 2 : 0},
            {QStringLiteral("turn"), box.turn * 180 / std::numbers::pi}, {QStringLiteral("curved"), curved},
            {QStringLiteral("start"), nameOf(endsOf(line).first)}, {QStringLiteral("finish"), nameOf(endsOf(line).second)}};
}

void SheetEdit::apply(const QString& key, const std::function<void(Note&)>& change)
{
    const auto touch = [&](Note& note) {
        const auto before = note.kind == Note::Kind::Text ? std::optional(frameOf(note, style_)) : std::nullopt;
        change(note);
        // Nothing may become invisible.
        if (isBox(note.kind) && !note.filled && !note.outlined) (key == QStringLiteral("fill") ? note.outlined : note.filled) = true;
        // Aligned another way, text stays where it is.
        if (before && key == QStringLiteral("align")) note = moved(note, before->at(-1, 1) - frameOf(note, style_).at(-1, 1));
        // Turned, it turns about its middle.
        if (before && key == QStringLiteral("turn")) note = moved(note, before->centre - frameOf(note, style_).centre);
    };
    // What is set is how the next of its kind looks too, but for what belongs to this one.
    const auto own = key == QStringLiteral("turn") || key == QStringLiteral("curved") || isSize(key);
    if (!own)
        for (const auto* one : subjects())
            if (one->id != 0) change(like(one->kind));
    if (typed_) {
        touch(*typed_);
        emit typingChanged();
    } else if (!selectedNotes_.empty()) {
        // While a slider is dragged it is one change.
        const auto goesOn = key == lastKey_ && lastSet_.isValid() && lastSet_.elapsed() < 800 && !undo_.empty();
        auto next = now_;
        for (auto& note : next.notes)
            if (holds(selectedNotes_, note.id)) touch(note);
        if (goesOn) {
            now_ = std::move(next);
            emit changed();
            emit drawingChanged();
        } else {
            commit(std::move(next));
        }
        lastKey_ = key;
        lastSet_.start();
    } else if (const auto kind = kindOf(tool_)) {
        touch(like(*kind));
        if (draft_) {
            change(*draft_);
            emit drawingChanged();
        }
    }
    emit lookChanged();
}

void SheetEdit::set(const QString& key, const QVariant& value)
{
    const auto number = value.toDouble();
    if (isSize(key)) {
        if (!(number > 0) || number > 1e9 || !scene_ || selectedNotes_.empty() || typed_) return;
        NoteSize size;
        (key == QStringLiteral("width") ? size.width : key == QStringLiteral("height") ? size.height : key == QStringLiteral("diameter") ? size.diameter : size.length) = number;
        apply(key, [&](Note& n) { n = withSize(std::move(n), size, scaleAt(*scene_, middleOf(n))); });
        return;
    }
    const auto name = value.toString();
    const auto none = name == QStringLiteral("none");
    if (key == QStringLiteral("color")) {
        apply(key, [&](Note& n) { if (!isBox(n.kind)) n.color = colorFrom(name); });
    } else if (key == QStringLiteral("fill")) {
        apply(key, [&](Note& n) {
            if (isLine(n.kind) ? n.kind != Note::Kind::Arrow : n.kind == Note::Kind::Dimension) return;
            n.filled = !none;
            if (!none) n.fill = {Color::Kind::Rgb, colorFrom(name).rgb};
        });
    } else if (key == QStringLiteral("fillOpacity")) {
        apply(key, [&](Note& n) { n.fillOpacity = std::clamp(number, 0.1, 1.0); });
    } else if (key == QStringLiteral("stroke")) {
        apply(key, [&](Note& n) {
            if (!isBox(n.kind) && n.kind != Note::Kind::Text) return;
            n.outlined = !none;
            if (!none) (n.kind == Note::Kind::Text ? n.outline : n.color) = colorFrom(name);
        });
    } else if (key == QStringLiteral("weight")) {
        if (number > 0 && number <= 5) apply(key, [&](Note& n) { n.weight = number; });
    } else if (key == QStringLiteral("dashed")) {
        apply(key, [&](Note& n) { n.dashed = value.toBool(); });
    } else if (key == QStringLiteral("size")) {
        if (!(number > 0) || number < baseSize_ / 100 || number > baseSize_ * 200) return;
        if (selectedNotes_.empty() && !typed_) sizeFactor_ = number / baseSize_;
        apply(key, [&](Note& n) {
            if (!hasWords(n.kind)) return;
            // Its box grows with it.
            if (n.wrap > 0) n.wrap *= number / n.size;
            n.size = number;
        });
    } else if (key == QStringLiteral("font")) {
        apply(key, [&](Note& n) { n.font.family = name.toStdString(); });
    } else if (key == QStringLiteral("bold")) {
        apply(key, [&](Note& n) { n.font.bold = value.toBool(); });
    } else if (key == QStringLiteral("italic")) {
        apply(key, [&](Note& n) { n.font.italic = value.toBool(); });
    } else if (key == QStringLiteral("align")) {
        apply(key, [&](Note& n) { n.align = static_cast<Note::Align>(std::clamp(value.toInt(), 0, 2)); });
    } else if (key == QStringLiteral("corner")) {
        if (number >= 0) apply(key, [&](Note& n) { n.corner = number; });
    } else if (key == QStringLiteral("turn")) {
        apply(key, [&](Note& n) { if (n.kind == Note::Kind::Text || n.kind == Note::Kind::Rectangle) n.turn = std::remainder(number, 360.0) * std::numbers::pi / 180; });
    } else if (key == QStringLiteral("leading")) {
        apply(key, [&](Note& n) { n.leading = std::clamp(number, 0.6, 3.0); });
    } else if (key == QStringLiteral("margin")) {
        apply(key, [&](Note& n) { n.margin = std::clamp(number, 0.0, 4.0); });
    } else if (key == QStringLiteral("start") || key == QStringLiteral("finish")) {
        const auto end = endFrom(name);
        if (end != Note::End::Usual) apply(key, [&](Note& n) { if (isLine(n.kind)) (key == QStringLiteral("start") ? n.start : n.finish) = end; });
    } else if (key == QStringLiteral("curved")) {
        const auto curved = value.toBool();
        // One point's own bend, when one is picked; else the whole line's, and the next ones'.
        const auto one = activeNode_;
        if (one < 0) curved_ = curved;
        for (auto& node : nodes_) {
            node.automatic = curved;
            if (!curved) node.in = node.out = {};
        }
        apply(key, [&](Note& n) {
            if (!isLine(n.kind) || n.path.size() < 3) return;
            auto nodes = n.path;
            for (std::size_t i = 0; i < nodes.size(); ++i) {
                if (one >= 0 && static_cast<int>(i) != one) continue;
                nodes[i].automatic = curved;
                if (!curved) nodes[i].in = nodes[i].out = {};
            }
            n = withNodes(n, std::move(nodes));
        });
    }
}

void SheetEdit::stepSize(const int by)
{
    const auto of = subjects();
    const auto it = std::find_if(of.begin(), of.end(), [](const Note* n) { return hasWords(n->kind); });
    if (it == of.end() || by == 0) return;
    static constexpr std::array<double, 13> kUsual{1, 1.2, 1.4, 1.8, 2, 2.5, 3, 3.5, 4, 5, 6, 7, 8};
    const auto now = (*it)->size;
    const auto tens = std::floor(std::log10(now));
    auto best = by > 0 ? 1e300 : 0.0;
    for (auto power = tens - 1; power <= tens + 1; ++power)
        for (const auto usual : kUsual) {
            const auto height = usual * std::pow(10.0, power);
            if (by > 0 && height > now * 1.001) best = std::min(best, height);
            if (by < 0 && height < now * 0.999) best = std::max(best, height);
        }
    set(QStringLiteral("size"), best);
}

void SheetEdit::reorder(const bool front)
{
    if (selectedNotes_.empty()) return;
    auto next = now_;
    std::stable_partition(next.notes.begin(), next.notes.end(), [&](const Note& n) { return holds(selectedNotes_, n.id) != front; });
    commit(std::move(next));
}

void SheetEdit::resetLook()
{
    apply(QStringLiteral("reset"), [this](Note& n) {
        const auto plain = usual(n.kind);
        n.color = plain.color;
        n.weight = plain.weight;
        n.dashed = false;
        n.size = baseSize_;
        n.font = {};
        n.filled = false;
        n.fillOpacity = 1;
        n.outlined = plain.outlined;
        n.outline = plain.outline;
        n.corner = -1;
        n.wrap = 0;
        n.leading = n.margin = 1;
        n.start = n.finish = Note::End::Usual;
    });
}

// --- the selection ----------------------------------------------------------------------------

const Note* SheetEdit::note(const std::uint32_t id) const
{
    const auto it = std::find_if(now_.notes.begin(), now_.notes.end(), [id](const Note& n) { return n.id == id; });
    return it == now_.notes.end() ? nullptr : &*it;
}

void SheetEdit::select(std::vector<std::uint32_t> notes, std::vector<std::uint32_t> entities)
{
    if (notes == selectedNotes_ && entities == selectedEntities_) return;
    selectedNotes_ = std::move(notes);
    selectedEntities_ = std::move(entities);
    activeNode_ = -1;
    hoveredGrip_ = {};
    lastKey_.clear();
    emit lookChanged();
    emit selectionChanged();
    emit stepChanged();
}

void SheetEdit::selectAll()
{
    if (!scene_ || !shown_ || tool_ != kSelect) return;
    std::vector<std::uint32_t> notes;
    for (const auto& note : now_.notes)
        if (note.page == scene_->page && visible(note)) notes.push_back(note.id);
    select(std::move(notes), pickBox(*scene_, *shown_, scene_->box.grown(1), true));
}

void SheetEdit::removeSelection()
{
    if (!nodes_.empty()) {
        undo();
        return;
    }
    // One point of a line, when one is picked and two are left without it.
    if (const auto one = gripped(); one && activeNode_ >= 0 && one->path.size() > 2) {
        auto nodes = one->path;
        nodes.erase(nodes.begin() + activeNode_);
        activeNode_ = -1;
        auto next = now_;
        for (auto& n : next.notes)
            if (n.id == one->id) n = withNodes(n, std::move(nodes));
        commit(std::move(next));
        emit stepChanged();
        return;
    }
    if (selectedCount() == 0) return;
    auto next = now_;
    std::erase_if(next.notes, [&](const Note& n) { return holds(selectedNotes_, n.id); });
    next.removed.insert(next.removed.end(), selectedEntities_.begin(), selectedEntities_.end());
    std::sort(next.removed.begin(), next.removed.end());
    next.removed.erase(std::unique(next.removed.begin(), next.removed.end()), next.removed.end());
    select({}, {});
    leave();
    commit(std::move(next));
}

std::optional<std::uint32_t> SheetEdit::noteAt(const Vec at, const double tolerance) const
{
    if (!scene_ || showOriginal_) return std::nullopt;
    std::optional<std::uint32_t> best;
    auto least = tolerance;
    // From the top: what is under something filled cannot be seen, or clicked.
    for (auto it = now_.notes.rbegin(); it != now_.notes.rend(); ++it) {
        if (it->page != scene_->page || !visible(*it)) continue;
        const auto shape = shapeOf(*it, style_);
        const auto distance = distanceTo(shape, style_, at);
        const auto inside = distance == 0 && !shape.backdrop.empty();
        if (best ? distance < least && !inside : distance <= least) {
            least = distance;
            best = it->id;
        }
        if (inside) break;
    }
    return best;
}

// --- text -------------------------------------------------------------------------------------

QVariantMap SheetEdit::typing() const
{
    if (!typed_) return {};
    const auto& n = *typed_;
    const auto box = wordsOf(n, style_);
    // The top of the words, at the side they stay at while more are typed.
    const auto side = n.kind != Note::Kind::Arrow ? static_cast<int>(n.align) - 1 : std::abs(box.centre.x - n.b.x) < n.size * 1e-6 ? 0 : box.centre.x < n.b.x ? 1 : -1;
    const auto at = n.kind == Note::Kind::Arrow ? box.at(side, 1) : n.a;
    return {{QStringLiteral("x"), at.x}, {QStringLiteral("y"), at.y}, {QStringLiteral("height"), n.size}, {QStringLiteral("em"), noteEm(n.font) * n.size}, {QStringLiteral("text"), QString::fromStdString(n.text)},
            {QStringLiteral("color"), nameOf(inkOf(n))}, {QStringLiteral("side"), side}, {QStringLiteral("optional"), n.kind == Note::Kind::Arrow},
            {QStringLiteral("font"), QString::fromStdString(n.font.family)}, {QStringLiteral("bold"), n.font.bold}, {QStringLiteral("italic"), n.font.italic},
            {QStringLiteral("turn"), n.kind == Note::Kind::Text ? n.turn * 180 / std::numbers::pi : 0}, {QStringLiteral("wrap"), n.kind == Note::Kind::Text ? n.wrap : 0},
            {QStringLiteral("fill"), n.filled ? nameOf(n.fill) : QString()}, {QStringLiteral("padX"), n.filled ? 0.9 * n.margin * n.size : 0}, {QStringLiteral("padY"), n.filled ? 0.7 * n.margin * n.size : 0},
            {QStringLiteral("corner"), n.corner >= 0 ? n.corner : n.size * 0.75}};
}

void SheetEdit::finishTyping(const QString& text)
{
    if (!typed_) return;
    auto note = *std::exchange(typed_, std::nullopt);
    // Spaces and empty lines around the words are not part of them.
    auto words = text;
    words.replace(QChar::ParagraphSeparator, QLatin1Char('\n')).replace(QChar::LineSeparator, QLatin1Char('\n'));
    note.text = words.trimmed().toStdString();
    auto next = now_;
    const auto there = std::find_if(next.notes.begin(), next.notes.end(), [&](const Note& n) { return n.id == note.id; });
    const auto kept = !note.text.empty() || note.kind == Note::Kind::Arrow;
    if (!kept) {
        if (there != next.notes.end()) next.notes.erase(there);
    } else if (there != next.notes.end()) {
        *there = note;
    } else {
        next.notes.push_back(note);
    }
    commit(std::move(next));
    if (kept && active_) finished(note);
    emit typingChanged();
    emit lookChanged();
    emit stepChanged();
    emit drawingChanged();
}

// What was just added is in hand: selected, to be moved, shaped or given another look.
void SheetEdit::finished(Note note)
{
    if (tool_ != kSelect) {
        tool_ = kSelect;
        emit toolChanged();
    }
    select({note.id}, {});
}

void SheetEdit::typed(const QString& text)
{
    if (!typed_) return;
    typed_->text = text.toStdString();
    emit typingChanged();
    emit drawingChanged();
}

void SheetEdit::settleTyping()
{
    if (typed_) finishTyping(QString::fromStdString(typed_->text));
}

void SheetEdit::cancelTyping()
{
    if (!typed_) return;
    // An arrow without words is still an arrow.
    const auto arrow = typedIsNew_ && typed_->kind == Note::Kind::Arrow;
    if (arrow) {
        finishTyping({});
        return;
    }
    typed_.reset();
    emit typingChanged();
    emit lookChanged();
    emit stepChanged();
    emit drawingChanged();
}

bool SheetEdit::stepBack()
{
    if (!active_) return false;
    if (typed_) cancelTyping();
    else if (finishLine()) return true;
    else if (draft_) dropDraft();
    else if (selectedCount() > 0) select({}, {});
    else if (tool_ != kSelect) setTool(kSelect);
    else return false;
    return true;
}

// --- drawing ----------------------------------------------------------------------------------

SheetEdit::Spot SheetEdit::snapped(const Pointer& pointer, const std::uint32_t except) const
{
    Spot spot{pointer.at, SnapKind::None};
    if (!scene_ || !shown_) return spot;
    auto least = pointer.tolerance;
    if (const auto found = snap(*scene_, *shown_, pointer.at, pointer.tolerance, true); found.kind != SnapKind::None) {
        spot = {found.at, found.kind};
        // A point of something added wins over a mere spot on a line.
        least = found.kind == SnapKind::On ? pointer.tolerance : length(found.at - pointer.at);
    }
    for (const auto& note : now_.notes) {
        if (note.page != scene_->page || (except != 0 && note.id == except)) continue;
        for (const auto& [at, kind] : pointsOf(note))
            if (const auto distance = length(at - pointer.at); distance < least) {
                least = distance;
                spot = {at, kind};
            }
    }
    return spot;
}

Vec SheetEdit::constrained(const Vec from, const Spot& to, const bool shift, const bool square) const
{
    if (!shift) return to.at;
    const auto d = to.at - from;
    if (square) {
        const auto side = std::max(std::abs(d.x), std::abs(d.y));
        return from + Vec{d.x < 0 ? -side : side, d.y < 0 ? -side : side};
    }
    const auto turn = std::numbers::pi / 4;
    const auto angle = std::round(std::atan2(d.y, d.x) / turn) * turn;
    const Vec way{std::cos(angle), std::sin(angle)};
    // As far along as the point under the pointer: in line with an edge it snaps to.
    return from + way * std::max(0.0, dot(d, way));
}

void SheetEdit::begin(const Pointer& pointer, const Spot& spot)
{
    const auto kind = kindOf(tool_);
    if (!kind || !scene_) return;
    Note note = like(*kind);
    note.page = static_cast<std::uint32_t>(scene_->page);
    note.layer = drawnOn();
    note.a = note.b = note.c = spot.at;
    note.scale = scaleAt(*scene_, spot.at);
    step_ = 1;
    if (*kind == Note::Kind::Dimension && spot.kind != SnapKind::Centre) {
        // On a line or an arc away from its ends, or anywhere on a circle, the whole of it is
        // meant. Its middle is where most people click one.
        // What was added is measured like the rest, and is over it.
        Scene added;
        added.document = scene_->document;
        added.page = scene_->page;
        added.scale = scene_->scale;
        added.modelScale = scene_->modelScale;
        static_cast<void>(addNotes(added, notesOf(scene_->page), *scene_, style_));
        auto hit = pick(added, *shown_, pointer.at, pointer.tolerance);
        const auto& on = hit ? added : *scene_;
        if (!hit) hit = pick(*scene_, *shown_, pointer.at, pointer.tolerance);
        if (hit) {
            const auto target = targetOf(on, *hit);
            const auto ends = spot.kind == SnapKind::End || spot.kind == SnapKind::Intersection;
            const auto whole = target.kind == Target::Kind::Circle && wholeCircle(on, *shown_, target);
            if (target.kind == Target::Kind::Line && !ends) {
                note.a = target.a;
                note.b = target.b;
                step_ = 2;
            } else if (target.kind == Target::Kind::Circle && (whole || !ends)) {
                note.a = target.centre;
                note.b = target.centre + Vec{target.radius, 0};
                note.measure = whole ? Note::Measure::Diameter : Note::Measure::Radius;
                step_ = 2;
            }
        }
    }
    draft_ = note;
    if (isLine(*kind)) {
        nodes_.clear();
        nodes_.emplace_back();
        nodes_.back().at = spot.at;
        emit changed(); // there is something to undo
    }
    emit stepChanged();
    emit drawingChanged();
}

// --- lines, point by point --------------------------------------------------------------------

// The line so far and on to the pointer.
void SheetEdit::showLine(const Pointer& pointer)
{
    if (!draft_ || nodes_.empty()) return;
    auto nodes = nodes_;
    if (pulling_ && dragged_) {
        // Pulled out of the point like a pen's stroke, both ways at once.
        auto& node = nodes_.back();
        node.out = constrained(node.at, {pointer.at, SnapKind::None}, pointer.shift, false) - node.at;
        node.in = node.out * -1;
        node.automatic = false;
        nodes = nodes_;
        readout_.clear();
    } else {
        PathNode next;
        next.at = constrained(nodes.back().at, snapped(pointer), pointer.shift, false);
        nodes.push_back(next);
        const auto real = length(next.at - nodes[nodes.size() - 2].at) / scaleAt(*scene_, next.at);
        readout_ = QLocale::c().toString(real, 'f', style_.decimals);
    }
    *draft_ = withNodes(*draft_, std::move(nodes));
    emit drawingChanged();
}

void SheetEdit::addNode(const Pointer& pointer)
{
    PathNode node;
    node.at = constrained(nodes_.back().at, snapped(pointer), pointer.shift, false);
    if (length(node.at - nodes_.back().at) <= pointer.tolerance * 1e-3) return;
    node.automatic = curved_;
    nodes_.push_back(node);
    pulling_ = true;
    dragged_ = false;
    *draft_ = withNodes(*draft_, nodes_);
    emit changed();
    emit stepChanged();
    emit drawingChanged();
}

bool SheetEdit::finishLine()
{
    if (!draft_ || nodes_.size() < 2) return false;
    *draft_ = withNodes(*draft_, std::exchange(nodes_, {}));
    pulling_ = begun_ = false;
    readout_.clear();
    finishDraft();
    return true;
}

void SheetEdit::extend(const Pointer& pointer, const Spot& spot)
{
    if (!draft_) return;
    auto& note = *draft_;
    if (note.kind == Note::Kind::Dimension) {
        if (step_ == 1) {
            note.b = spot.at;
            // Shown while the second point is looked for: the line between, just off them.
            note.c = note.b;
            note.measure = Note::Measure::Aligned;
        } else {
            note.c = pointer.at;
            if (note.measure != Note::Measure::Radius && note.measure != Note::Measure::Diameter) note.measure = measureFor(note.a, note.b, note.c);
        }
    } else if (isLine(note.kind)) {
        showLine(pointer);
        return;
    } else if (note.kind != Note::Kind::Text) {
        note.b = constrained(note.a, spot, pointer.shift && note.kind != Note::Kind::Circle, note.kind == Note::Kind::Rectangle);
        note.c = note.b;
    }
    emit drawingChanged();
}

bool SheetEdit::advance(const Pointer& pointer, const Spot& spot)
{
    if (!draft_) return false;
    extend(pointer, spot);
    const auto& note = *draft_;
    if (length(note.b - note.a) <= pointer.tolerance * 1e-3) return false; // nowhere yet
    if (note.kind == Note::Kind::Dimension && step_ == 1) {
        step_ = 2;
        emit stepChanged();
        return false;
    }
    return true;
}

void SheetEdit::finishDraft()
{
    if (!draft_) return;
    auto note = *std::exchange(draft_, std::nullopt);
    step_ = 0;
    note.id = nextId_++;
    if (note.kind == Note::Kind::Text || note.kind == Note::Kind::Arrow) {
        typed_ = note;
        typedIsNew_ = true;
        emit typingChanged();
    } else {
        auto next = now_;
        next.notes.push_back(note);
        commit(std::move(next));
        // Dimensions come one after another.
        if (note.kind != Note::Kind::Dimension && active_) finished(note);
    }
    emit lookChanged();
    emit stepChanged();
    emit drawingChanged();
}

void SheetEdit::dropDraft()
{
    begun_ = false;
    if (!draft_ && step_ == 0) return;
    draft_.reset();
    step_ = 0;
    pulling_ = false;
    readout_.clear();
    if (!std::exchange(nodes_, {}).empty()) emit changed();
    emit stepChanged();
    emit drawingChanged();
}

// --- handles ----------------------------------------------------------------------------------

std::optional<Note> SheetEdit::gripped() const
{
    if (!active_ || tool_ != kSelect || typed_ || showOriginal_ || selectedNotes_.size() != 1 || !selectedEntities_.empty()) return std::nullopt;
    if (reshaped_) return reshaped_;
    const auto* one = note(selectedNotes_.front());
    return one ? std::optional(*one) : std::nullopt;
}

std::vector<SheetEdit::GripPoint> SheetEdit::grips(const double pixel) const
{
    std::vector<GripPoint> points;
    const auto note = gripped();
    if (!note || (moving_ && dragged_) || !(pixel > 0)) return points;
    if (hasFrame(*note)) {
        const auto frame = frameOf(*note, style_);
        const auto wide = frame.width / pixel;
        const auto high = frame.height / pixel;
        const auto add = [&](const Grip grip, const int index, const Vec at) { points.push_back({grip, index, at}); };
        for (int i = 0; i < 4; ++i) add(Grip::Corner, i, frame.at(kCorners[static_cast<std::size_t>(i)].x, kCorners[static_cast<std::size_t>(i)].y));
        for (int i = 0; i < 4 && note->kind != Note::Kind::Circle; ++i) {
            // Of a text only how wide its lines may be.
            if (note->kind == Note::Kind::Text && i % 2 == 0) continue;
            if ((i % 2 == 0 ? wide : high) < (note->kind == Note::Kind::Text ? 22 : 36)) continue;
            add(Grip::Side, i, frame.at(kSides[static_cast<std::size_t>(i)].x, kSides[static_cast<std::size_t>(i)].y));
        }
        if (note->kind != Note::Kind::Circle) {
            add(Grip::Turn, 0, frame.at(0, 1) + up(frame.along) * (28 * pixel));
            const auto shaped = note->kind == Note::Kind::Rectangle || note->filled || note->outlined;
            if (shaped && std::min(wide, high) >= 44) {
                const auto inset = std::clamp(cornerOf(*note, frame), 12 * pixel, std::min(frame.width, frame.height) / 2);
                for (int i = 0; i < 4; ++i) {
                    const auto& c = kCorners[static_cast<std::size_t>(i)];
                    add(Grip::Radius, i, frame.at(c.x, c.y) - frame.along * (c.x * inset) - up(frame.along) * (c.y * inset));
                }
            }
        }
        return points;
    }
    if (note->kind == Note::Kind::Dimension) {
        points.push_back({Grip::Place, 0, note->c});
        if (note->measure != Note::Measure::Radius && note->measure != Note::Measure::Diameter) {
            points.push_back({Grip::Node, 0, note->a});
            points.push_back({Grip::Node, 1, note->b});
        }
        return points;
    }
    const auto nodes = nodesOf(*note);
    for (std::size_t i = 0; i + 1 < nodes.size(); ++i)
        if (length(nodes[i + 1].at - nodes[i].at) > 40 * pixel) points.push_back({Grip::Between, static_cast<int>(i), pointOn(nodes[i], nodes[i + 1], 0.5)});
    for (std::size_t i = 0; i < nodes.size(); ++i) points.push_back({Grip::Node, static_cast<int>(i), nodes[i].at});
    if (activeNode_ >= 0 && activeNode_ < static_cast<int>(nodes.size())) {
        const auto& node = nodes[static_cast<std::size_t>(activeNode_)];
        if (length(node.in) > 0) points.push_back({Grip::In, activeNode_, node.at + node.in});
        if (length(node.out) > 0) points.push_back({Grip::Out, activeNode_, node.at + node.out});
    }
    return points;
}

SheetEdit::GripPoint SheetEdit::gripAt(const Pointer& pointer) const
{
    const auto pixel = pointer.pixel > 0 ? pointer.pixel : pointer.tolerance / 8;
    const auto points = grips(pixel);
    if (points.empty()) return {};
    const auto note = gripped();
    const auto framed = hasFrame(*note);
    const auto frame = framed ? frameOf(*note, style_) : NoteFrame{};
    // Something small is still to be moved by its middle.
    const auto small = framed && std::min(frame.width, frame.height) < 24 * pixel && frame.contains(pointer.at);
    GripPoint best;
    auto least = 9 * pixel;
    for (const auto& point : points) {
        // The one it is turned by is larger.
        const auto distance = length(point.at - pointer.at) * (point.grip == Grip::Turn ? 0.7 : 1);
        if (small && distance > 3 * pixel) continue;
        // Later ones lie over earlier ones.
        if (distance <= least) {
            least = distance;
            best = point;
        }
    }
    return best;
}

Qt::CursorShape SheetEdit::cursor() const
{
    if (tool_ != kSelect) return Qt::CrossCursor;
    const auto& grip = grip_.grip != Grip::None ? grip_ : hoveredGrip_;
    if (grip.grip == Grip::None) return over_ || (moving_ && dragged_) ? Qt::SizeAllCursor : Qt::ArrowCursor;
    if (grip.grip == Grip::Turn) return grip_.grip == Grip::Turn ? Qt::ClosedHandCursor : Qt::OpenHandCursor;
    if (grip.grip != Grip::Corner && grip.grip != Grip::Side) return Qt::PointingHandCursor;
    const auto note = gripped();
    if (!note) return Qt::ArrowCursor;
    const auto frame = frameOf(*note, style_);
    const auto& c = grip.grip == Grip::Corner ? kCorners[static_cast<std::size_t>(grip.index)] : kSides[static_cast<std::size_t>(grip.index)];
    const auto way = frame.along * c.x + up(frame.along) * c.y;
    const auto eighth = ((static_cast<int>(std::lround(std::atan2(way.y, way.x) / (std::numbers::pi / 4))) % 4) + 4) % 4;
    return std::array{Qt::SizeHorCursor, Qt::SizeBDiagCursor, Qt::SizeVerCursor, Qt::SizeFDiagCursor}[static_cast<std::size_t>(eighth)];
}

// What the note is with the handle where the pointer is. From how it was when the drag began,
// so that nothing adds up on the way.
void SheetEdit::reshape(const Pointer& pointer)
{
    auto note = gripFrom_;
    const auto pixel = pointer.pixel > 0 ? pointer.pixel : pointer.tolerance / 8;
    const auto frame = hasFrame(note) ? frameOf(note, style_) : NoteFrame{};
    const auto y = up(frame.along);
    const auto free = pointer.at + gripOffset_;
    // At a point of the drawing when it is near one.
    const auto near = [&] {
        const auto spot = snapped(pointer, note.id);
        hover_.clear();
        if (spot.kind == SnapKind::None || spot.kind == SnapKind::On) return free;
        hover_ = {{QStringLiteral("kind"), QStringLiteral("vertex")}, {QStringLiteral("point"), QPointF(spot.at.x, spot.at.y)}, {QStringLiteral("eligible"), true}};
        return spot.at;
    };
    readout_.clear();
    switch (grip_.grip) {
    case Grip::Corner:
    case Grip::Side: {
        const auto corner = grip_.grip == Grip::Corner;
        const auto c = corner ? kCorners[static_cast<std::size_t>(grip_.index)] : kSides[static_cast<std::size_t>(grip_.index)];
        const auto fixed = frame.at(-c.x, -c.y);
        if (note.kind == Note::Kind::Text && corner) {
            const auto across = frame.at(c.x, c.y) - fixed;
            const auto size = rounded(std::clamp(note.size * dot(free - fixed, across) / std::max(dot(across, across), 1e-300), std::max(baseSize_ / 50, 4 * pixel), baseSize_ * 100));
            const auto times = size / note.size;
            note.size = size;
            note.wrap *= times;
            if (note.corner > 0) note.corner *= times;
            note.a = fixed + (note.a - fixed) * times;
            readout_ = sizeText(size);
            break;
        }
        if (note.kind == Note::Kind::Text) {
            const auto room = frame.width - wordsOf(note, style_).width;
            note.wrap = std::max(dot(free - fixed, frame.along) * c.x - room, note.size * 2);
            const auto now = frameOf(note, style_);
            note = moved(note, frame.at(-c.x, 1) - now.at(-c.x, 1));
            break;
        }
        const auto d = (note.turn == 0 ? near() : free) - fixed;
        const auto least = 4 * pixel;
        auto wide = c.x == 0 ? frame.width : std::max(dot(d, frame.along) * c.x, least);
        auto high = c.y == 0 ? frame.height : std::max(dot(d, y) * c.y, least);
        if (note.kind == Note::Kind::Circle || (pointer.shift && corner)) {
            const auto times = std::max(wide / std::max(frame.width, 1e-300), high / std::max(frame.height, 1e-300));
            wide = frame.width * times;
            high = frame.height * times;
        }
        const auto centre = fixed + frame.along * (c.x * wide / 2) + y * (c.y * high / 2);
        const auto scale = scaleAt(*scene_, centre);
        if (note.kind == Note::Kind::Circle) {
            note.a = centre;
            note.b = centre + Vec{wide / 2, 0};
            readout_ = QStringLiteral("Ø") + sizeText(wide / scale);
        } else {
            note.a = centre - Vec{wide / 2, high / 2};
            note.b = centre + Vec{wide / 2, high / 2};
            readout_ = sizeText(wide / scale) + QStringLiteral(" × ") + sizeText(high / scale);
        }
        break;
    }
    case Grip::Turn: {
        const auto d = pointer.at - frame.centre;
        auto degrees = std::atan2(d.y, d.x) * 180 / std::numbers::pi - 90;
        if (pointer.shift) degrees = std::round(degrees / 15) * 15;
        // Straight is what is nearly always meant near it.
        else if (const auto straight = std::round(degrees / 90) * 90; std::abs(degrees - straight) < 3) degrees = straight;
        else degrees = std::round(degrees);
        degrees = std::remainder(degrees, 360.0);
        if (std::abs(degrees) < 1e-9) degrees = 0;
        note.turn = degrees * std::numbers::pi / 180;
        note = moved(note, frame.centre - frameOf(note, style_).centre);
        readout_ = sizeText(degrees) + QStringLiteral("°");
        break;
    }
    case Grip::Radius: {
        // Along the way in from the corner; its handle never sits quite in it. Where two or four of
        // them have met, it is whichever corner it is dragged to.
        const auto by = [&] {
            auto least = 1e300;
            for (const auto index : met_) {
                const auto& c = kCorners[static_cast<std::size_t>(index)];
                least = std::min(least, dot(pointer.at - pressedAt_.at, frame.along * -c.x + y * -c.y) * 0.5);
            }
            return least;
        }();
        const auto most = std::min(frame.width, frame.height) / 2;
        const auto was = cornerOf(note, frame);
        auto radius = std::clamp(was < 12 * pixel && by > 0 ? was + by * (1 + (12 * pixel - was) / std::max(most, 12 * pixel)) : was + by, 0.0, most);
        if (radius < 1.5 * pixel) radius = 0;
        else if (most - radius < 2 * pixel) radius = most;
        else radius = rounded(radius);
        note.corner = radius;
        readout_ = QStringLiteral("R ") + sizeText(radius / scaleAt(*scene_, frame.centre));
        break;
    }
    case Grip::Place:
        note.c = free;
        if (note.measure != Note::Measure::Radius && note.measure != Note::Measure::Diameter) note.measure = measureFor(note.a, note.b, note.c);
        break;
    case Grip::Node:
    case Grip::Between: {
        if (note.kind == Note::Kind::Dimension) {
            (grip_.index == 0 ? note.a : note.b) = near();
            break;
        }
        auto nodes = nodesOf(note);
        auto index = static_cast<std::size_t>(grip_.index);
        if (grip_.grip == Grip::Between) {
            const auto smooth = curved_ || std::any_of(nodes.begin(), nodes.end(), [](const PathNode& node) { return node.curved(); });
            nodes = withNodeAt(std::move(nodes), index, 0.5);
            nodes[++index].automatic = smooth;
        }
        auto to = near();
        if (pointer.shift) to = constrained(nodes[index > 0 ? index - 1 : 1].at, {to, SnapKind::None}, true, false);
        // The ends of a line that closes stay together.
        const auto last = nodes.size() - 1;
        const auto closed = last > 1 && length(nodes.front().at - nodes.back().at) <= 1e-9 * (std::abs(nodes.front().at.x) + std::abs(nodes.front().at.y) + 1);
        nodes[index].at = to;
        if (closed && (index == 0 || index == last)) nodes[index == 0 ? last : 0].at = to;
        note = withNodes(note, std::move(nodes));
        break;
    }
    case Grip::In:
    case Grip::Out: {
        auto nodes = nodesOf(note);
        auto& node = nodes[static_cast<std::size_t>(grip_.index)];
        auto& pulled = grip_.grip == Grip::In ? node.in : node.out;
        auto& other = grip_.grip == Grip::In ? node.out : node.in;
        const auto wasSmooth = length(pulled) > 0 && length(other) > 0 && dot(unit(pulled), unit(other)) < -0.999;
        pulled = constrained(node.at, {free, SnapKind::None}, pointer.shift, false) - node.at;
        // The other side turns with it, as long as it is, unless it is let go with Alt.
        if (wasSmooth && !pointer.alt && length(pulled) > 0) other = unit(pulled) * -length(other);
        node.automatic = false;
        note = withNodes(note, std::move(nodes));
        break;
    }
    case Grip::None: return;
    }
    reshaped_ = std::move(note);
    emit hoverChanged();
    emit lookChanged();
    emit drawingChanged();
}

// --- the pointer ------------------------------------------------------------------------------

void SheetEdit::press(const Pointer& pointer)
{
    if (!scene_ || !shown_) return;
    pressed_ = true;
    dragged_ = false;
    pressedAt_ = pointer;
    dragBy_ = {};
    if (tool_ == kSelect) {
        if (const auto grip = pointer.shift && gripAt(pointer).grip == Grip::None ? GripPoint{} : gripAt(pointer); grip.grip != Grip::None) {
            const auto one = *gripped();
            if (isLine(one.kind) && grip.grip == Grip::Node && activeNode_ != grip.index) {
                activeNode_ = grip.index;
                emit lookChanged();
                emit stepChanged();
                emit drawingChanged();
            }
            if (pointer.twice) {
                // Back to what suits it: no angle, its usual corners, lines as they were typed.
                pressed_ = false;
                if (grip.grip == Grip::Turn) set(QStringLiteral("turn"), 0);
                else if (isLine(one.kind) && grip.grip == Grip::Node && one.path.size() > 2) set(QStringLiteral("curved"), !one.path[static_cast<std::size_t>(grip.index)].curved());
                else if (grip.grip == Grip::Radius) apply(QStringLiteral("corner"), [](Note& n) { n.corner = -1; });
                else if (one.kind == Note::Kind::Text && grip.grip == Grip::Side) apply(QStringLiteral("align"), [](Note& n) { n.wrap = 0; });
                return;
            }
            grip_ = grip;
            gripFrom_ = one;
            met_.clear();
            for (const auto& point : grips(pointer.pixel))
                if (point.grip == grip.grip && length(point.at - grip.at) <= pointer.pixel) met_.push_back(point.index);
            gripOffset_ = grip.at - pointer.at;
            return;
        }
        const auto under = noteAt(pointer.at, pointer.tolerance);
        if (pointer.twice && under) {
            if (const auto* one = note(*under); one && (one->kind == Note::Kind::Text || one->kind == Note::Kind::Arrow)) {
                typed_ = *one;
                typedIsNew_ = false;
                pressed_ = false;
                select({}, {});
                emit typingChanged();
                emit stepChanged();
                emit drawingChanged();
                return;
            }
        }
        // One that is not selected yet is, so that a drag moves it straight away.
        if (under && !holds(selectedNotes_, *under)) {
            auto notes = pointer.shift ? selectedNotes_ : std::vector<std::uint32_t>{};
            notes.push_back(*under);
            select(std::move(notes), pointer.shift ? selectedEntities_ : std::vector<std::uint32_t>{});
            begun_ = true;
        }
        moving_ = under.has_value();
        return;
    }
    if (!draft_) {
        begin(pointer, snapped(pointer));
        begun_ = true;
    } else if (!nodes_.empty()) {
        // Once more where the last one is, or back where it began: that was the whole of it.
        const auto reach = pointer.tolerance * 0.75;
        if (nodes_.size() > 1 && (pointer.twice || length(pointer.at - nodes_.back().at) <= reach)) {
            pressed_ = false;
            finishLine();
        } else if (nodes_.size() > 2 && draft_->kind == Note::Kind::Line && length(pointer.at - nodes_.front().at) <= reach) {
            PathNode node;
            node.at = nodes_.front().at;
            nodes_.push_back(node);
            pressed_ = false;
            finishLine();
        } else if (!pointer.twice) {
            addNode(pointer);
        }
    }
}

void SheetEdit::move(const Pointer& pointer, const bool pressed)
{
    if (!scene_ || !shown_ || typed_) return;
    if (pressed && length(pointer.at - pressedAt_.at) > pointer.tolerance * 0.5) dragged_ = true;
    if (tool_ == kSelect) {
        if (pressed && pressed_ && grip_.grip != Grip::None) {
            if (dragged_) reshape(pointer);
            return;
        }
        if (pressed && pressed_ && dragged_) {
            if (moving_) {
                auto by = pointer.at - pressedAt_.at;
                if (pointer.shift) by = constrained({}, {by, SnapKind::None}, true, false);
                dragBy_ = by;
            } else {
                Box band;
                band.add(pressedAt_.at);
                band.add(pointer.at);
                band_ = band;
                // As in CAD: dragged to the left, whatever it touches counts.
                bandTouches_ = pointer.at.x < pressedAt_.at.x;
            }
            emit drawingChanged();
            return;
        }
        hoveredGrip_ = gripAt(pointer);
        const auto wasNote = hoveredNote_;
        const auto wasEntity = hoveredEntity_;
        hoveredNote_ = noteAt(pointer.at, pointer.tolerance);
        hoveredEntity_.reset();
        over_ = hoveredNote_ && holds(selectedNotes_, *hoveredNote_);
        if (hoveredGrip_.grip != Grip::None) hoveredNote_.reset();
        else if (!hoveredNote_)
            if (const auto hit = pick(*scene_, *shown_, pointer.at, pointer.tolerance, true)) hoveredEntity_ = scene_->items[hit->item].entity;
        if (wasNote != hoveredNote_ || wasEntity != hoveredEntity_) emit drawingChanged();
        return;
    }
    const auto spot = snapped(pointer);
    hover_.clear();
    const auto placing = draft_ && draft_->kind == Note::Kind::Dimension && step_ == 2;
    if (spot.kind != SnapKind::None && !placing) {
        const auto* kind = spot.kind == SnapKind::End ? "vertex" : spot.kind == SnapKind::Middle ? "midpoint" : spot.kind == SnapKind::Centre ? "centre"
            : spot.kind == SnapKind::Intersection ? "intersection" : "edgePoint";
        hover_ = {{QStringLiteral("kind"), QString::fromLatin1(kind)}, {QStringLiteral("point"), QPointF(spot.at.x, spot.at.y)}, {QStringLiteral("eligible"), true}};
    }
    emit hoverChanged();
    if (draft_) extend(pointer, spot);
}

void SheetEdit::release(const Pointer& pointer)
{
    if (!std::exchange(pressed_, false) || !scene_ || !shown_) return;
    if (tool_ == kSelect) {
        if (std::exchange(grip_, {}).grip != Grip::None) {
            readout_.clear();
            if (!hover_.isEmpty()) {
                hover_.clear();
                emit hoverChanged();
            }
            if (auto note = std::exchange(reshaped_, std::nullopt)) {
                auto next = now_;
                // A point added between two is the one in hand.
                if (note->path.size() > nodesOf(gripFrom_).size()) activeNode_ = -1;
                for (auto& n : next.notes)
                    if (n.id == note->id) n = *note;
                commit(std::move(next));
            }
            emit stepChanged();
            emit drawingChanged();
            return;
        }
        const auto moving = std::exchange(moving_, false);
        const auto begun = std::exchange(begun_, false);
        if (moving && dragged_) {
            auto next = now_;
            for (auto& note : next.notes)
                if (holds(selectedNotes_, note.id)) note = moved(note, dragBy_);
            dragBy_ = {};
            commit(std::move(next));
            return;
        }
        if (band_) {
            const auto box = *std::exchange(band_, std::nullopt);
            auto notes = pointer.shift ? selectedNotes_ : std::vector<std::uint32_t>{};
            auto entities = pointer.shift ? selectedEntities_ : std::vector<std::uint32_t>{};
            for (const auto& note : now_.notes) {
                if (note.page != scene_->page || showOriginal_ || !visible(note) || holds(notes, note.id)) continue;
                const auto shape = shapeOf(note, style_);
                if (bandTouches_ ? shape.box.intersects(box) : box.contains(shape.box)) notes.push_back(note.id);
            }
            auto found = pickBox(*scene_, *shown_, box, bandTouches_);
            if (entities.empty()) {
                entities = std::move(found);
            } else {
                entities.insert(entities.end(), found.begin(), found.end());
                std::sort(entities.begin(), entities.end());
                entities.erase(std::unique(entities.begin(), entities.end()), entities.end());
            }
            select(std::move(notes), std::move(entities));
            emit drawingChanged();
            return;
        }
        if (dragged_) return;
        auto notes = selectedNotes_;
        auto entities = selectedEntities_;
        if (const auto under = noteAt(pointer.at, pointer.tolerance)) {
            if (pointer.shift && !begun) flip(notes, *under);
            else if (!pointer.shift) {
                notes = {*under};
                entities.clear();
            }
        } else if (const auto hit = pick(*scene_, *shown_, pointer.at, pointer.tolerance, true)) {
            const auto entity = scene_->items[hit->item].entity;
            if (pointer.shift) flip(entities, entity);
            else {
                notes.clear();
                entities = {entity};
            }
        } else if (!pointer.shift) {
            notes.clear();
            entities.clear();
        }
        select(std::move(notes), std::move(entities));
        return;
    }
    if (!draft_) return;
    const auto began = std::exchange(begun_, false);
    if (draft_->kind == Note::Kind::Text) {
        finishDraft();
        return;
    }
    if (!nodes_.empty()) {
        pulling_ = false;
        // Dragged from its first point: a straight line, and that is all of it.
        if (began && dragged_) {
            PathNode node;
            node.at = constrained(nodes_.back().at, snapped(pointer), pointer.shift, false);
            if (length(node.at - nodes_.back().at) > pointer.tolerance * 1e-3) nodes_.push_back(node);
            finishLine();
        }
        return;
    }
    // Pressed here to start: done on release only when dragged to somewhere else.
    if (began && !dragged_) return;
    if (advance(pointer, snapped(pointer))) finishDraft();
}

void SheetEdit::leave()
{
    const auto had = hoveredNote_ || hoveredEntity_;
    hoveredNote_.reset();
    hoveredEntity_.reset();
    hoveredGrip_ = {};
    over_ = false;
    if (!hover_.isEmpty()) {
        hover_.clear();
        emit hoverChanged();
    }
    if (had) emit drawingChanged();
}

std::vector<Note> SheetEdit::notesShown() const
{
    std::vector<Note> result;
    if (!scene_ || showOriginal_) return result;
    const auto shifted = moving_ && dragged_;
    for (const auto& note : now_.notes) {
        if (note.page != scene_->page || !visible(note) || (typed_ && typed_->id == note.id && typed_->kind == Note::Kind::Text)) continue;
        if (typed_ && typed_->id == note.id) {
            // The arrow stays while its words are typed over.
            result.push_back(*typed_);
            result.back().text.clear();
            continue;
        }
        if (reshaped_ && reshaped_->id == note.id) {
            result.push_back(*reshaped_);
            continue;
        }
        result.push_back(shifted && holds(selectedNotes_, note.id) ? moved(note, dragBy_) : note);
    }
    // Its words are typed over it, so they are not drawn.
    if (typed_ && typedIsNew_ && typed_->kind == Note::Kind::Arrow) {
        result.push_back(*typed_);
        result.back().text.clear();
    }
    if (draft_ && draft_->kind != Note::Kind::Text && (length(draft_->b - draft_->a) > 0 || !draft_->path.empty())) result.push_back(*draft_);
    for (auto& note : result) note = onLayer(std::move(note), *scene_->document, now_.layers);
    return result;
}

// --- kept with the file -----------------------------------------------------------------------

QJsonObject SheetEdit::toJson(const Document& document) const
{
    if (!edited()) return {};
    QJsonArray notes;
    for (const auto& n : now_.notes) {
        QJsonObject object{{QStringLiteral("kind"), static_cast<int>(n.kind)}, {QStringLiteral("measure"), static_cast<int>(n.measure)}, {QStringLiteral("page"), static_cast<int>(n.page)},
                                 {QStringLiteral("at"), QJsonArray{n.a.x, n.a.y, n.b.x, n.b.y, n.c.x, n.c.y}}, {QStringLiteral("scale"), n.scale}, {QStringLiteral("text"), QString::fromStdString(n.text)},
                                 {QStringLiteral("color"), nameOf(n.color)}, {QStringLiteral("weight"), n.weight}, {QStringLiteral("dashed"), n.dashed}, {QStringLiteral("size"), n.size}, {QStringLiteral("outlined"), n.outlined}};
        // The rest only where it is not as usual.
        if (!n.path.empty()) {
            QJsonArray path;
            for (const auto& p : n.path) path.append(QJsonArray{p.at.x, p.at.y, p.in.x, p.in.y, p.out.x, p.out.y, p.automatic});
            object.insert(QStringLiteral("path"), path);
        }
        object.insert(QStringLiteral("id"), static_cast<qint64>(n.id));
        if (n.layer >= 0) object.insert(QStringLiteral("layer"), n.layer);
        if (n.start != Note::End::Usual) object.insert(QStringLiteral("start"), nameOf(n.start));
        if (n.finish != Note::End::Usual) object.insert(QStringLiteral("finish"), nameOf(n.finish));
        if (n.filled) object.insert(QStringLiteral("fill"), nameOf(n.fill));
        if (n.fillOpacity != 1) object.insert(QStringLiteral("fillOpacity"), n.fillOpacity);
        if (n.kind == Note::Kind::Text) object.insert(QStringLiteral("outline"), nameOf(n.outline));
        if (n.corner >= 0) object.insert(QStringLiteral("corner"), n.corner);
        if (n.turn != 0) object.insert(QStringLiteral("turn"), n.turn);
        if (n.align != Note::Align::Left) object.insert(QStringLiteral("align"), static_cast<int>(n.align));
        if (n.wrap > 0) object.insert(QStringLiteral("wrap"), n.wrap);
        if (n.leading != 1) object.insert(QStringLiteral("leading"), n.leading);
        if (n.margin != 1) object.insert(QStringLiteral("margin"), n.margin);
        if (!n.font.family.empty()) object.insert(QStringLiteral("font"), QString::fromStdString(n.font.family));
        if (n.font.bold) object.insert(QStringLiteral("bold"), true);
        if (n.font.italic) object.insert(QStringLiteral("italic"), true);
        notes.append(object);
    }
    QJsonArray removed;
    for (const auto entity : now_.removed) removed.append(static_cast<qint64>(entity));
    QJsonArray layers;
    for (const auto& layer : now_.layers.layers)
        layers.append(QJsonObject{{QStringLiteral("name"), QString::fromStdString(layer.name)}, {QStringLiteral("color"), nameOf(layer.color)},
                                  {QStringLiteral("line"), QString::fromStdString(document.linetypes[static_cast<std::size_t>(layer.linetype)].name)}, {QStringLiteral("removed"), layer.removed}});
    QJsonArray moved;
    for (const auto& [entity, layer] : now_.layers.moved) moved.append(QJsonArray{static_cast<qint64>(entity), static_cast<qint64>(layer)});
    return {{QStringLiteral("notes"), notes}, {QStringLiteral("removed"), removed}, {QStringLiteral("entities"), static_cast<qint64>(document.entities.size())},
            {QStringLiteral("fileLayers"), static_cast<qint64>(document.layers.size())}, {QStringLiteral("layers"), layers}, {QStringLiteral("moved"), moved}};
}

void SheetEdit::fromJson(const QJsonObject& json, const Document& document)
{
    now_ = {};
    undo_.clear();
    redo_.clear();
    // Layers by their place in the file, which is the same file as long as it has as many.
    if (json.value(QStringLiteral("fileLayers")).toInteger() == static_cast<qint64>(document.layers.size())) {
        for (const auto& entry : json.value(QStringLiteral("layers")).toArray()) {
            const auto object = entry.toObject();
            const auto line = object.value(QStringLiteral("line")).toString().toStdString();
            const auto it = std::find_if(document.linetypes.begin(), document.linetypes.end(), [&](const loupe::sheet::Linetype& one) { return one.name == line; });
            now_.layers.layers.push_back({object.value(QStringLiteral("name")).toString().toStdString(), colorFrom(object.value(QStringLiteral("color")).toString()),
                                          it == document.linetypes.end() ? 0 : static_cast<std::int32_t>(it - document.linetypes.begin()), object.value(QStringLiteral("removed")).toBool()});
        }
        if (now_.layers.layers.size() < document.layers.size()) now_.layers.layers.clear();
    }
    const auto layerCount = static_cast<int>(std::max(document.layers.size(), now_.layers.layers.size()));
    for (const auto& entry : json.value(QStringLiteral("notes")).toArray()) {
        const auto object = entry.toObject();
        const auto at = object.value(QStringLiteral("at")).toArray();
        const auto kind = object.value(QStringLiteral("kind")).toInt(-1);
        const auto measure = object.value(QStringLiteral("measure")).toInt();
        const auto page = object.value(QStringLiteral("page")).toInt(-1);
        if (at.size() != 6 || kind < 0 || kind > static_cast<int>(Note::Kind::Dimension) || measure < 0 || measure > static_cast<int>(Note::Measure::Diameter) || page < 0
            || page >= static_cast<int>(document.pages.size()))
            continue;
        Note n;
        const auto id = static_cast<std::uint32_t>(std::clamp<qint64>(object.value(QStringLiteral("id")).toInteger(), 0, 0x7FFFFFFF));
        n.id = id > 0 && !note(id) ? id : nextId_;
        nextId_ = std::max(nextId_, n.id + 1);
        n.kind = static_cast<Note::Kind>(kind);
        n.measure = static_cast<Note::Measure>(measure);
        n.page = static_cast<std::uint32_t>(page);
        n.a = {at[0].toDouble(), at[1].toDouble()};
        n.b = {at[2].toDouble(), at[3].toDouble()};
        n.c = {at[4].toDouble(), at[5].toDouble()};
        n.scale = object.value(QStringLiteral("scale")).toDouble(1);
        if (const auto layer = object.value(QStringLiteral("layer")).toInt(-1); layer < layerCount) n.layer = std::max(-1, layer);
        n.text = object.value(QStringLiteral("text")).toString().toStdString();
        n.color = colorFrom(object.value(QStringLiteral("color")).toString());
        n.weight = object.value(QStringLiteral("weight")).toDouble(0.35);
        n.dashed = object.value(QStringLiteral("dashed")).toBool();
        n.size = object.value(QStringLiteral("size")).toDouble(2.5);
        n.outlined = object.value(QStringLiteral("outlined")).toBool(isBox(n.kind));
        if (isLine(n.kind)) {
            std::vector<PathNode> path;
            for (const auto& point : object.value(QStringLiteral("path")).toArray()) {
                const auto p = point.toArray();
                if (p.size() != 7) continue;
                path.push_back({{p[0].toDouble(), p[1].toDouble()}, {p[2].toDouble(), p[3].toDouble()}, {p[4].toDouble(), p[5].toDouble()}, p[6].toBool()});
            }
            n = withNodes(n, std::move(path));
            n.start = endFrom(object.value(QStringLiteral("start")).toString());
            n.finish = endFrom(object.value(QStringLiteral("finish")).toString());
        }
        if (const auto fill = object.value(QStringLiteral("fill")).toString(); !fill.isEmpty()) {
            n.filled = true;
            n.fill = {Color::Kind::Rgb, colorFrom(fill).rgb};
        }
        n.fillOpacity = std::clamp(object.value(QStringLiteral("fillOpacity")).toDouble(1), 0.0, 1.0);
        n.outline = colorFrom(object.value(QStringLiteral("outline")).toString());
        n.corner = object.value(QStringLiteral("corner")).toDouble(-1);
        n.turn = object.value(QStringLiteral("turn")).toDouble();
        n.align = static_cast<Note::Align>(std::clamp(object.value(QStringLiteral("align")).toInt(), 0, 2));
        n.wrap = std::max(0.0, object.value(QStringLiteral("wrap")).toDouble());
        n.leading = std::clamp(object.value(QStringLiteral("leading")).toDouble(1), 0.1, 10.0);
        n.margin = std::clamp(object.value(QStringLiteral("margin")).toDouble(1), 0.0, 10.0);
        n.font = {object.value(QStringLiteral("font")).toString().toStdString(), object.value(QStringLiteral("bold")).toBool(), object.value(QStringLiteral("italic")).toBool()};
        if (!(n.size > 0) || !(n.scale > 0) || !(n.weight > 0)) continue;
        now_.notes.push_back(std::move(n));
    }
    // By their place in the file, which is the same file as long as it holds as many.
    if (json.value(QStringLiteral("entities")).toInteger() == static_cast<qint64>(document.entities.size())) {
        for (const auto& entry : json.value(QStringLiteral("moved")).toArray()) {
            const auto pair = entry.toArray();
            const auto entity = pair.at(0).toInteger(-1);
            const auto layer = pair.at(1).toInteger(-1);
            if (entity >= 0 && entity < static_cast<qint64>(document.entities.size()) && layer >= 0 && layer < layerCount) now_.layers.moved[static_cast<std::uint32_t>(entity)] = static_cast<std::uint32_t>(layer);
        }
        for (const auto& entry : json.value(QStringLiteral("removed")).toArray())
            if (const auto entity = entry.toInteger(-1); entity >= 0 && entity < static_cast<qint64>(document.entities.size())) now_.removed.push_back(static_cast<std::uint32_t>(entity));
    }
    std::sort(now_.removed.begin(), now_.removed.end());
    emit changed();
}

} // namespace loupe::app::sheet
