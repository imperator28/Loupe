#include "app/sheet/SheetEdit.h"

#include "app/sheet/SheetText.h"

#include <QJsonArray>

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

double factorOf(const QString& size) { return size == QStringLiteral("s") ? 0.7 : size == QStringLiteral("l") ? 1.5 : 1; }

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
    if (!heights.empty()) {
        const auto middle = heights.begin() + static_cast<std::ptrdiff_t>(heights.size() / 2);
        std::nth_element(heights.begin(), middle, heights.end());
        // Not out of proportion to the page, whatever one stray text is.
        height = std::clamp(*middle, height / 6, height * 4);
    }
    const auto step = std::pow(10.0, std::floor(std::log10(height)) - 1);
    return std::round(height / step) * step;
}

std::vector<std::pair<Vec, SnapKind>> pointsOf(const Note& note)
{
    const auto middle = (note.a + note.b) * 0.5;
    switch (note.kind) {
    case Note::Kind::Line: return {{note.a, SnapKind::End}, {note.b, SnapKind::End}, {middle, SnapKind::Middle}};
    case Note::Kind::Rectangle:
        return {{note.a, SnapKind::End}, {note.b, SnapKind::End}, {{note.a.x, note.b.y}, SnapKind::End}, {{note.b.x, note.a.y}, SnapKind::End},
                {{middle.x, note.a.y}, SnapKind::Middle}, {{middle.x, note.b.y}, SnapKind::Middle}, {{note.a.x, middle.y}, SnapKind::Middle}, {{note.b.x, middle.y}, SnapKind::Middle}};
    case Note::Kind::Circle: return {{note.a, SnapKind::Centre}};
    case Note::Kind::Arrow: return {{note.a, SnapKind::End}, {note.b, SnapKind::End}};
    case Note::Kind::Text:
    case Note::Kind::Dimension: break;
    }
    return {};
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

} // namespace

SheetEdit::SheetEdit(QObject* parent)
    : QObject(parent)
{
    style_.width = [](const std::string& text) { return noteWidth(text); };
}

void SheetEdit::setDecimals(const int decimals)
{
    if (style_.decimals == decimals) return;
    style_.decimals = decimals;
    emit drawingChanged();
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
    dropDraft();
    settleTyping();
    select({}, {});
    scene_ = std::move(scene);
    shown_ = shown;
    leave();
    if (scene_) {
        baseSize_ = wordsHeight(*scene_);
        like_.size = baseSize_ * factorOf(size_);
    }
    show();
}

void SheetEdit::forgetAll()
{
    if (std::exchange(typed_, std::nullopt)) emit typingChanged();
    now_ = {};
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

std::vector<char> SheetEdit::removedFlags() const
{
    if (now_.removed.empty() || !scene_) return {};
    std::vector<char> flags(scene_->document->entities.size(), 0);
    for (const auto entity : now_.removed)
        if (entity < flags.size()) flags[entity] = 1;
    return flags;
}

void SheetEdit::commit(State next)
{
    if (next.notes == now_.notes && next.removed == now_.removed) return;
    undo_.push_back(std::move(now_));
    if (undo_.size() > kMostSteps) undo_.erase(undo_.begin());
    redo_.clear();
    now_ = std::move(next);
    if (showOriginal_) showOriginal_ = false;
    show();
    emit changed();
    emit drawingChanged();
}

void SheetEdit::undo()
{
    dropDraft();
    settleTyping();
    if (undo_.empty()) return;
    redo_.push_back(std::move(now_));
    now_ = std::move(undo_.back());
    undo_.pop_back();
    select({}, {});
    show();
    emit changed();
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
    select({}, {});
    show();
    emit changed();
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
    dropDraft();
    settleTyping();
    select({}, {});
    leave();
    active_ = active;
    tool_ = kSelect;
    if (!active) setShowOriginal(false);
    emit toolChanged();
    emit stepChanged();
}

void SheetEdit::setTool(const QString& tool)
{
    if (tool != kSelect && !kindOf(tool)) return;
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
    emit stepChanged();
}

QString SheetEdit::hint() const
{
    if (typed_) return tr("Type the text. Enter finishes, Shift+Enter starts a new line.");
    const auto kind = kindOf(tool_);
    if (!kind) return selectedCount() > 0 ? tr("Delete removes it. Shift-click adds to the selection.") : tr("Click something, or drag a box around it. Double-click added text to change it.");
    switch (*kind) {
    case Note::Kind::Dimension:
        return step_ == 0 ? tr("Click a line, a circle, or the first of two points.") : step_ == 1 ? tr("Click the second point.") : tr("Click where the dimension goes.");
    case Note::Kind::Text: return tr("Click where the text goes.");
    case Note::Kind::Arrow: return step_ == 0 ? tr("Click what the arrow points at.") : tr("Click where its text goes.");
    case Note::Kind::Line: return step_ == 0 ? tr("Click or drag from one end.") : tr("Click the other end. Shift keeps it straight or at 45°.");
    case Note::Kind::Rectangle: return step_ == 0 ? tr("Click or drag from a corner.") : tr("Click the opposite corner. Shift makes it square.");
    case Note::Kind::Circle: return step_ == 0 ? tr("Click or drag from the centre.") : tr("Click a point on its edge.");
    }
    return {};
}

QStringList SheetEdit::colors() const
{
    return {QStringLiteral("ink"), QStringLiteral("#FF3B30"), QStringLiteral("#FF9500"), QStringLiteral("#28A745"), QStringLiteral("#007AFF"), QStringLiteral("#AF52DE"), QStringLiteral("#8E8E93")};
}

QString SheetEdit::color() const { return nameOf(like_.color); }

void SheetEdit::applyStyle(const std::function<void(Note&)>& change)
{
    change(like_);
    if (typed_) change(*typed_);
    if (!selectedNotes_.empty()) {
        auto next = now_;
        for (auto& note : next.notes)
            if (holds(selectedNotes_, note.id)) change(note);
        commit(std::move(next));
    }
    emit styleChanged();
    if (typed_) emit typingChanged();
}

void SheetEdit::setColor(const QString& color)
{
    applyStyle([&](Note& note) { note.color = colorFrom(color); });
}
void SheetEdit::setWeight(const double weight)
{
    if (!(weight > 0) || weight > 5) return;
    applyStyle([&](Note& note) { note.weight = weight; });
}
void SheetEdit::setDashed(const bool dashed)
{
    applyStyle([&](Note& note) { note.dashed = dashed; });
}
void SheetEdit::setSize(const QString& size)
{
    size_ = size;
    applyStyle([&](Note& note) { note.size = baseSize_ * factorOf(size); });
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
    // The style bar shows what is selected, to change.
    if (selectedEntities_.empty() && selectedNotes_.size() == 1)
        if (const auto* one = note(selectedNotes_.front())) {
            like_.color = one->color;
            like_.weight = one->weight;
            like_.dashed = one->dashed;
            like_.size = one->size;
            const auto ratio = one->size / baseSize_;
            size_ = ratio < 0.85 ? QStringLiteral("s") : ratio > 1.25 ? QStringLiteral("l") : QStringLiteral("m");
            emit styleChanged();
        }
    emit selectionChanged();
    emit stepChanged();
}

void SheetEdit::selectAll()
{
    if (!scene_ || !shown_ || tool_ != kSelect) return;
    std::vector<std::uint32_t> notes;
    for (const auto& note : now_.notes)
        if (note.page == scene_->page) notes.push_back(note.id);
    select(std::move(notes), pickBox(*scene_, *shown_, scene_->box.grown(1), true));
}

void SheetEdit::removeSelection()
{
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
    for (const auto& note : now_.notes) {
        if (note.page != scene_->page) continue;
        if (const auto distance = distanceTo(shapeOf(note, style_), style_, at); distance <= least) {
            least = distance;
            best = note.id;
        }
    }
    return best;
}

// --- text -------------------------------------------------------------------------------------

QVariantMap SheetEdit::typing() const
{
    if (!typed_) return {};
    auto sample = *typed_;
    // Where the first line starts, whichever kind of note it is part of.
    auto at = sample.a;
    bool left = false;
    if (sample.kind == Note::Kind::Arrow) {
        left = sample.b.x < sample.a.x;
        at = sample.b + Vec{(left ? -0.5 : 0.5) * sample.size, sample.size / 2};
    }
    return {{QStringLiteral("x"), at.x}, {QStringLiteral("y"), at.y}, {QStringLiteral("height"), sample.size}, {QStringLiteral("em"), noteEm() * sample.size}, {QStringLiteral("text"), QString::fromStdString(sample.text)},
            {QStringLiteral("color"), nameOf(sample.color)}, {QStringLiteral("left"), left}, {QStringLiteral("optional"), sample.kind == Note::Kind::Arrow}};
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
    std::erase_if(next.notes, [&](const Note& n) { return n.id == note.id; });
    if (!note.text.empty() || note.kind == Note::Kind::Arrow) next.notes.push_back(note);
    commit(std::move(next));
    emit typingChanged();
    emit stepChanged();
    emit drawingChanged();
}

void SheetEdit::typed(const QString& text)
{
    if (typed_) typed_->text = text.toStdString();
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
    emit stepChanged();
    emit drawingChanged();
}

bool SheetEdit::stepBack()
{
    if (!active_) return false;
    if (typed_) cancelTyping();
    else if (draft_) dropDraft();
    else if (selectedCount() > 0) select({}, {});
    else if (tool_ != kSelect) setTool(kSelect);
    else return false;
    return true;
}

// --- drawing ----------------------------------------------------------------------------------

SheetEdit::Spot SheetEdit::snapped(const Pointer& pointer) const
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
        if (note.page != scene_->page) continue;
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
    Note note = like_;
    note.kind = *kind;
    note.page = static_cast<std::uint32_t>(scene_->page);
    note.a = note.b = note.c = spot.at;
    note.scale = scaleAt(*scene_, spot.at);
    step_ = 1;
    if (*kind == Note::Kind::Dimension && spot.kind != SnapKind::Centre) {
        // On a line or an arc away from its ends, or anywhere on a circle, the whole of it is
        // meant. Its middle is where most people click one.
        if (const auto hit = pick(*scene_, *shown_, pointer.at, pointer.tolerance)) {
            const auto target = targetOf(*scene_, *hit);
            const auto ends = spot.kind == SnapKind::End || spot.kind == SnapKind::Intersection;
            const auto whole = target.kind == Target::Kind::Circle && wholeCircle(*scene_, *shown_, target);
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
    emit stepChanged();
    emit drawingChanged();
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
    }
    emit stepChanged();
    emit drawingChanged();
}

void SheetEdit::dropDraft()
{
    begun_ = false;
    if (!draft_ && step_ == 0) return;
    draft_.reset();
    step_ = 0;
    emit stepChanged();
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
    }
}

void SheetEdit::move(const Pointer& pointer, const bool pressed)
{
    if (!scene_ || !shown_ || typed_) return;
    if (pressed && length(pointer.at - pressedAt_.at) > pointer.tolerance * 0.5) dragged_ = true;
    if (tool_ == kSelect) {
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
        const auto wasNote = hoveredNote_;
        const auto wasEntity = hoveredEntity_;
        hoveredNote_ = noteAt(pointer.at, pointer.tolerance);
        hoveredEntity_.reset();
        if (!hoveredNote_)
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
                if (note.page != scene_->page || showOriginal_ || holds(notes, note.id)) continue;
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
    // Pressed here to start: done on release only when dragged to somewhere else.
    if (began && !dragged_) return;
    if (advance(pointer, snapped(pointer))) finishDraft();
}

void SheetEdit::leave()
{
    const auto had = hoveredNote_ || hoveredEntity_;
    hoveredNote_.reset();
    hoveredEntity_.reset();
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
        if (note.page != scene_->page || (typed_ && typed_->id == note.id && typed_->kind == Note::Kind::Text)) continue;
        if (typed_ && typed_->id == note.id) {
            // The arrow stays while its words are typed over.
            result.push_back(note);
            result.back().text.clear();
            continue;
        }
        result.push_back(shifted && holds(selectedNotes_, note.id) ? moved(note, dragBy_) : note);
    }
    if (typed_ && typedIsNew_ && typed_->kind == Note::Kind::Arrow) {
        result.push_back(*typed_);
        result.back().text.clear();
    }
    if (draft_ && draft_->kind != Note::Kind::Text && length(draft_->b - draft_->a) > 0) result.push_back(*draft_);
    return result;
}

// --- kept with the file -----------------------------------------------------------------------

QJsonObject SheetEdit::toJson(const Document& document) const
{
    if (!edited()) return {};
    QJsonArray notes;
    for (const auto& n : now_.notes)
        notes.append(QJsonObject{{QStringLiteral("kind"), static_cast<int>(n.kind)}, {QStringLiteral("measure"), static_cast<int>(n.measure)}, {QStringLiteral("page"), static_cast<int>(n.page)},
                                 {QStringLiteral("at"), QJsonArray{n.a.x, n.a.y, n.b.x, n.b.y, n.c.x, n.c.y}}, {QStringLiteral("scale"), n.scale}, {QStringLiteral("text"), QString::fromStdString(n.text)},
                                 {QStringLiteral("color"), nameOf(n.color)}, {QStringLiteral("weight"), n.weight}, {QStringLiteral("dashed"), n.dashed}, {QStringLiteral("size"), n.size}});
    QJsonArray removed;
    for (const auto entity : now_.removed) removed.append(static_cast<qint64>(entity));
    return {{QStringLiteral("notes"), notes}, {QStringLiteral("removed"), removed}, {QStringLiteral("entities"), static_cast<qint64>(document.entities.size())}};
}

void SheetEdit::fromJson(const QJsonObject& json, const Document& document)
{
    now_ = {};
    undo_.clear();
    redo_.clear();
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
        n.id = nextId_++;
        n.kind = static_cast<Note::Kind>(kind);
        n.measure = static_cast<Note::Measure>(measure);
        n.page = static_cast<std::uint32_t>(page);
        n.a = {at[0].toDouble(), at[1].toDouble()};
        n.b = {at[2].toDouble(), at[3].toDouble()};
        n.c = {at[4].toDouble(), at[5].toDouble()};
        n.scale = object.value(QStringLiteral("scale")).toDouble(1);
        n.text = object.value(QStringLiteral("text")).toString().toStdString();
        n.color = colorFrom(object.value(QStringLiteral("color")).toString());
        n.weight = object.value(QStringLiteral("weight")).toDouble(0.35);
        n.dashed = object.value(QStringLiteral("dashed")).toBool();
        n.size = object.value(QStringLiteral("size")).toDouble(2.5);
        if (!(n.size > 0) || !(n.scale > 0) || !(n.weight > 0)) continue;
        now_.notes.push_back(std::move(n));
    }
    // By their place in the file, which is the same file as long as it holds as many.
    if (json.value(QStringLiteral("entities")).toInteger() == static_cast<qint64>(document.entities.size()))
        for (const auto& entry : json.value(QStringLiteral("removed")).toArray())
            if (const auto entity = entry.toInteger(-1); entity >= 0 && entity < static_cast<qint64>(document.entities.size())) now_.removed.push_back(static_cast<std::uint32_t>(entity));
    std::sort(now_.removed.begin(), now_.removed.end());
    emit changed();
}

} // namespace loupe::app::sheet
