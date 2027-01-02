#include "app/sheet/SheetMeasure.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QHash>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace loupe::app::sheet {
namespace {

using namespace loupe::sheet;

const QString kAuto = QStringLiteral("auto");
const QString kPoint = QStringLiteral("point");
const QString kEdge = QStringLiteral("edge");
const QString kRadius = QStringLiteral("radius");
const QString kAngle = QStringLiteral("angle");
const QString kArea = QStringLiteral("area");

QString nameOf(const std::string_view label)
{
    static const QHash<QByteArrayView, const char*> names{
        {"Length", QT_TRANSLATE_NOOP("SheetMeasure", "Length")}, {"Diameter", QT_TRANSLATE_NOOP("SheetMeasure", "Diameter")},
        {"Radius", QT_TRANSLATE_NOOP("SheetMeasure", "Radius")}, {"Distance", QT_TRANSLATE_NOOP("SheetMeasure", "Distance")},
        {"Angle", QT_TRANSLATE_NOOP("SheetMeasure", "Angle")}, {"Other side", QT_TRANSLATE_NOOP("SheetMeasure", "Other side")},
        {"Centre to centre", QT_TRANSLATE_NOOP("SheetMeasure", "Centre to centre")}, {"Wall", QT_TRANSLATE_NOOP("SheetMeasure", "Wall")},
        {"Gap", QT_TRANSLATE_NOOP("SheetMeasure", "Gap")}, {"Circumference", QT_TRANSLATE_NOOP("SheetMeasure", "Circumference")},
        {"Angle to X", QT_TRANSLATE_NOOP("SheetMeasure", "Angle to X")}, {"Arc angle", QT_TRANSLATE_NOOP("SheetMeasure", "Arc angle")},
        {"Arc length", QT_TRANSLATE_NOOP("SheetMeasure", "Arc length")}, {"Centre to line", QT_TRANSLATE_NOOP("SheetMeasure", "Centre to line")},
        {"Whole length", QT_TRANSLATE_NOOP("SheetMeasure", "Whole length")}, {"Whole perimeter", QT_TRANSLATE_NOOP("SheetMeasure", "Whole perimeter")}};
    const auto key = QByteArrayView(label.data(), static_cast<qsizetype>(label.size()));
    const auto it = names.constFind(key);
    return it == names.cend() ? QString::fromUtf8(key) : SheetMeasure::tr(*it);
}

} // namespace

QString Reading::text() const
{
    if (number.isEmpty() || unit.isEmpty()) return number;
    return unit == QStringLiteral("°") ? number + unit : number + QLatin1Char(' ') + unit;
}

SheetMeasure::SheetMeasure(QObject* parent)
    : QObject(parent)
{
}

Reading SheetMeasure::read(const Value& value) const
{
    // Exact to a micrometre, without zeros that say nothing.
    const auto number = [](const double amount, const int places) {
        auto text = QString::number(amount, 'f', places);
        while (text.contains(QLatin1Char('.')) && (text.endsWith(QLatin1Char('0')) || text.endsWith(QLatin1Char('.')))) {
            const auto point = text.endsWith(QLatin1Char('.'));
            text.chop(1);
            if (point) break;
        }
        return text == QStringLiteral("-0") ? QStringLiteral("0") : text;
    };
    const auto inches = unit_ == QStringLiteral("in") || unit_ == QStringLiteral("ft");
    const auto length = inches ? millimetres_ / 25.4 : millimetres_;
    const auto name = inches ? QStringLiteral("in") : QStringLiteral("mm");
    switch (value.quantity) {
    case Quantity::Angle: return {number(value.value * 180 / std::numbers::pi, 3), QStringLiteral("°")};
    case Quantity::Area: return {number(value.value * length * length, inches ? 4 : 2), name + QStringLiteral("²")};
    case Quantity::Length: break;
    }
    return {number(value.value * length, inches ? 4 : 3), name};
}

// --- what a click takes -----------------------------------------------------------------------

std::optional<SheetMeasure::Pick> SheetMeasure::pickAt(const Vec at, const double tolerance, QString* reason) const
{
    auto taken = pickIn(at, tolerance, reason);
    if (!taken || taken->free || taken->target.kind == Target::Kind::None || taken->target.item < page_->items.size()) return taken;
    taken->note = ids_[taken->target.item - page_->items.size()];
    taken->part = taken->target.prim - scene_->items[taken->target.item].first;
    return taken;
}

std::optional<SheetMeasure::Pick> SheetMeasure::pickIn(const Vec at, const double tolerance, QString* reason) const
{
    if (!scene_ || !shown_) return std::nullopt;
    const auto& scene = *scene_;
    const auto asPoint = [&](const Snap& point) {
        Pick pick;
        pick.target = targetOf(point.at, scaleIn(scene, scene.items[point.item].view));
        pick.target.item = point.item;
        pick.target.prim = point.prim;
        pick.snap = point.kind;
        return pick;
    };
    if (mode_ == kPoint) {
        const auto point = snap(scene, *shown_, at, tolerance, true);
        if (point.kind != SnapKind::None) return asPoint(point);
        Pick pick;
        pick.target = targetOf(at, scaleAt(scene, at));
        pick.free = true;
        return pick;
    }
    if (mode_ == kArea) return std::nullopt;
    const auto hit = pick(scene, *shown_, at, tolerance);
    if (mode_ == kAuto) {
        // A point wins close by; the middle of a line only very close, or the line could not be had.
        const auto point = snap(scene, *shown_, at, tolerance, false);
        const auto reach = point.kind == SnapKind::Middle ? tolerance * 0.5 : tolerance;
        // So does a circle over the end of a leader or a hatch line on it.
        const auto onCircle = [&] {
            if (point.kind != SnapKind::End || !hit) return false;
            const auto& prim = scene.prims[hit->prim];
            return prim.kind == Prim::Kind::Arc && std::abs(prim.sweep) >= 2 * std::numbers::pi - 1e-9 && length(nearestOn(scene, prim, point.at) - point.at) <= tolerance * 0.05;
        };
        if (point.kind != SnapKind::None && length(point.at - at) <= reach && !onCircle()) return asPoint(point);
    }
    if (!hit) return std::nullopt;
    Pick pick;
    pick.target = targetOf(scene, *hit);
    if (pick.target.kind == Target::Kind::None) return std::nullopt;
    if (mode_ == kRadius && pick.target.kind != Target::Kind::Circle) *reason = tr("Not round. Pick a circle or an arc.");
    if (mode_ == kAngle && pick.target.kind != Target::Kind::Line) *reason = tr("A curve has no single direction. Pick a straight line.");
    return pick;
}

QVariantMap SheetMeasure::describe(const Pick& pick) const
{
    const auto length = [&](const double value) { return read({"", Quantity::Length, value / pick.target.scale}).text(); };
    const auto& target = pick.target;
    QString kind = QStringLiteral("edge");
    QString title;
    QString detail;
    if (pick.region.closed) return {{QStringLiteral("kind"), QStringLiteral("area")}, {QStringLiteral("title"), tr("Closed shape")},
                                    {QStringLiteral("detail"), read({"", Quantity::Area, pick.region.area}).text()}, {QStringLiteral("point"), QPointF(target.at.x, target.at.y)}};
    if (target.kind == Target::Kind::Point) {
        switch (pick.snap) {
        case SnapKind::End: kind = QStringLiteral("vertex"); title = tr("End point"); break;
        case SnapKind::Middle: kind = QStringLiteral("midpoint"); title = tr("Midpoint");
            // A whole circle has no middle: these are its four sides.
            if (const auto& prim = scene_->prims[target.prim]; prim.kind == Prim::Kind::Arc && std::abs(prim.sweep) >= 2 * std::numbers::pi - 1e-9) title = tr("Quadrant point");
            break;
        case SnapKind::Centre:
            kind = QStringLiteral("centre");
            title = tr("Circle centre");
            if (const auto& prim = scene_->prims[target.prim]; prim.kind == Prim::Kind::Arc) detail = tr("of Ø %1").arg(length(2 * loupe::sheet::length(prim.u)));
            break;
        case SnapKind::Intersection: kind = QStringLiteral("intersection"); title = tr("Crossing"); break;
        case SnapKind::On: kind = QStringLiteral("edgePoint"); title = tr("Point on a line"); break;
        case SnapKind::None: kind = QStringLiteral("surfacePoint"); title = tr("Any point"); break;
        }
    } else if (target.kind == Target::Kind::Line) {
        title = tr("Line");
        detail = length(loupe::sheet::length(target.b - target.a));
    } else if (target.kind == Target::Kind::Circle) {
        const auto whole = std::abs(scene_->prims[target.prim].sweep) >= 2 * std::numbers::pi - 1e-9;
        title = whole ? tr("Circle") : tr("Arc");
        detail = whole ? QStringLiteral("Ø ") + length(2 * target.radius) : QStringLiteral("R ") + length(target.radius);
    } else {
        title = tr("Curve");
        detail = length(primLength(*scene_, scene_->prims[target.prim]));
    }
    return {{QStringLiteral("kind"), kind}, {QStringLiteral("title"), title}, {QStringLiteral("detail"), detail},
            {QStringLiteral("point"), QPointF(target.at.x, target.at.y)}};
}

void SheetMeasure::hoverAt(const Vec at, const double tolerance)
{
    freshen();
    QString reason;
    hovered_ = pickAt(at, tolerance, &reason);
    hover_.clear();
    if (hovered_) {
        hover_ = describe(*hovered_);
        hover_[QStringLiteral("eligible")] = reason.isEmpty();
        hover_[QStringLiteral("reason")] = reason;
        if (!reason.isEmpty()) hovered_.reset();
    }
    emit hoverChanged();
}

void SheetMeasure::hoverNothing()
{
    if (!hovered_ && hover_.isEmpty()) return;
    hovered_.reset();
    hover_.clear();
    emit hoverChanged();
}

bool SheetMeasure::same(const Pick& a, const Pick& b)
{
    if (a.region.closed || b.region.closed) return a.region.closed && b.region.closed && std::abs(a.region.area - b.region.area) < 1e-9 * a.region.area
        && std::abs(a.region.perimeter - b.region.perimeter) < 1e-9 * a.region.perimeter && length(a.region.loops.front().front() - b.region.loops.front().front()) < 1e-9 * a.region.perimeter;
    if (a.target.kind != b.target.kind) return false;
    return a.target.kind == Target::Kind::Point ? a.target.at.x == b.target.at.x && a.target.at.y == b.target.at.y : a.target.prim == b.target.prim && a.target.item == b.target.item;
}

void SheetMeasure::clickAt(const Vec at, const double tolerance, const bool additive)
{
    if (!scene_) return;
    freshen();
    refusal_.clear();
    text_.clear();
    QString reason;
    auto taken = pickAt(at, tolerance, &reason);
    if (!reason.isEmpty()) {
        refusal_ = reason;
        refresh();
        return;
    }
    if (!taken && (mode_ == kArea || mode_ == kAuto)) {
        const auto hit = mode_ == kAuto ? pick(*scene_, *shown_, at, tolerance) : std::nullopt;
        if (hit && scene_->prims[hit->prim].kind == Prim::Kind::Text && words_) {
            text_ = words_(scene_->texts[scene_->prims[hit->prim].index]);
        } else {
            Pick shape;
            shape.region = regionAt(*scene_, *shown_, at);
            shape.target.at = at;
            if (shape.region.closed && !ids_.empty()) {
                const auto without = regionAt(*page_, *shown_, at);
                shape.added = !without.closed || std::abs(without.area - shape.region.area) > 1e-9 * shape.region.area;
            }
            if (shape.region.closed || !shape.region.gaps.empty()) taken = std::move(shape);
        }
        if (mode_ == kArea && !taken) refusal_ = tr("No closed shape here. Click inside an outline.");
    }
    if (mode_ == kAuto && (!taken || taken->target.kind == Target::Kind::None)) picks_.clear();
    if (taken) {
        const auto open = taken->target.kind == Target::Kind::None && !taken->region.closed;
        const auto again = std::find_if(picks_.begin(), picks_.end(), [&](const Pick& p) { return !open && same(p, *taken); });
        if (multiPick()) {
            if (additive && again != picks_.end()) {
                picks_.erase(again);
            } else {
                if (!additive || open) picks_.clear();
                std::erase_if(picks_, [](const Pick& p) { return p.target.kind == Target::Kind::None && !p.region.closed; });
                picks_.push_back(std::move(*taken));
            }
        } else if (again != picks_.end() && picks_.size() < static_cast<std::size_t>(requiredPickCount())) {
            picks_.erase(again); // the same one again lets go of it
        } else {
            if (picks_.size() >= static_cast<std::size_t>(requiredPickCount()) || (!picks_.empty() && picks_.front().target.kind == Target::Kind::None)) picks_.clear();
            picks_.push_back(std::move(*taken));
        }
    } else if (mode_ != kAuto && refusal_.isEmpty() && !picks_.empty() && !additive) {
        picks_.clear();
    }
    refresh();
}

// --- what it measures -------------------------------------------------------------------------

SheetMeasure::Outcome SheetMeasure::evaluate(const Scene& scene, const QString& mode, const std::vector<Pick>& picks) const
{
    Outcome outcome;
    if (picks.empty()) return outcome;
    const auto detail = [&](const QString& label, const QString& value) {
        outcome.details.append(QVariantMap{{QStringLiteral("label"), label}, {QStringLiteral("value"), value}});
    };
    const auto& first = picks.front();
    if (first.target.kind == Target::Kind::None) {
        if (!first.region.closed) {
            auto widest = 0.0;
            for (const auto& [from, to] : first.region.gaps) widest = std::max(widest, length(to - from));
            outcome.title = tr("Not closed: widest gap");
            outcome.value = read({"", Quantity::Length, widest / first.region.scale});
            detail(tr("Gaps"), QString::number(first.region.gaps.size()));
            return outcome;
        }
        double area = 0;
        double perimeter = 0;
        int holes = 0;
        for (const auto& pick : picks) {
            area += pick.region.area;
            perimeter += pick.region.perimeter;
            holes += pick.region.holes;
        }
        outcome.valid = true;
        outcome.title = picks.size() == 1 ? tr("Area") : tr("Total area · %1 shapes").arg(picks.size());
        outcome.value = read({"", Quantity::Area, area});
        detail(tr("Perimeter"), read({"", Quantity::Length, perimeter}).text());
        if (holes > 0) detail(tr("Holes taken out"), QString::number(holes));
    } else if (mode == kEdge) {
        double total = 0;
        for (const auto& pick : picks) total += primLength(scene, scene.prims[pick.target.prim]) / pick.target.scale;
        outcome.valid = true;
        outcome.title = picks.size() == 1 ? tr("Length") : tr("Total length · %1 lines").arg(picks.size());
        outcome.value = read({"", Quantity::Length, total});
        outcome.measurement = measure(scene, first.target);
        if (picks.size() == 1)
            for (const auto& value : outcome.measurement.details)
                if (value.label != "Circumference" && value.label != "Arc length") detail(nameOf(value.label), read(value).text());
        if (picks.size() > 1 || first.target.kind != Target::Kind::Line) {
            outcome.measurement.mark = Measurement::Mark::Label;
            outcome.measurement.from = outcome.measurement.to = picks.back().target.at;
        }
    } else {
        auto& m = outcome.measurement;
        if (picks.size() == 1 && mode != kAngle && mode != kPoint) m = measure(scene, first.target);
        if (picks.size() == 2) m = measure(first.target, picks[1].target);
        if (!m.valid) return outcome;
        if (mode == kAngle && m.main.quantity != Quantity::Angle) {
            outcome.warning = tr("The lines are parallel.");
        } else if (m.onSheet) {
            outcome.warning = tr("Between views of different scales, so this is the distance on the sheet.");
        }
        outcome.valid = true;
        outcome.title = nameOf(m.main.label);
        outcome.value = read(m.main);
        for (const auto& value : m.details) detail(nameOf(value.label), read(value).text());
    }
    if (outcome.valid && outcome.warning.isEmpty() && !unitKnown_ && outcome.value.unit != QStringLiteral("°"))
        outcome.warning = tr("The file does not say its unit: %1 is assumed.").arg(unit_);
    return outcome;
}

void SheetMeasure::refresh()
{
    outcome_ = scene_ ? evaluate(*scene_, mode_, picks_) : Outcome{};
    if (picks_.size() == 2 && !multiPick() && !outcome_.valid) refusal_ = tr("There is nothing to measure between these two.");
    if (!text_.isEmpty()) {
        outcome_.title = tr("Text");
        outcome_.value = {text_, {}};
    }
    if (outcome_.valid && outcome_.warning.isEmpty() && mode_ == kAuto && picks_.size() == 1 && picks_.front().target.kind != Target::Kind::None)
        outcome_.method = tr("Click another to measure between them.");
    emit changed();
}

std::optional<Vec> SheetMeasure::tagAt(const std::vector<Pick>& picks, const Outcome& outcome)
{
    if (picks.empty() || !outcome.valid) return std::nullopt;
    const auto& m = outcome.measurement;
    if (m.valid && m.mark == Measurement::Mark::Angle) return m.corner;
    if (m.valid && (m.mark == Measurement::Mark::Distance || m.mark == Measurement::Mark::Radius)) return (m.from + m.to) * 0.5;
    if (m.valid && m.mark == Measurement::Mark::Label) return m.from;
    const auto& last = picks.back();
    return last.target.at;
}

// --- the panel --------------------------------------------------------------------------------

void SheetMeasure::setModeName(const QString& mode)
{
    if (mode == mode_ || !QStringList{kAuto, kPoint, kEdge, kRadius, kAngle, kArea}.contains(mode)) return;
    mode_ = mode;
    emit modeChanged();
    hoverNothing();
    clearPicks();
}

int SheetMeasure::requiredPickCount() const { return mode_ == kAuto || mode_ == kPoint || mode_ == kAngle ? 2 : 1; }
bool SheetMeasure::multiPick() const { return mode_ == kEdge || mode_ == kArea; }

QVariantList SheetMeasure::pickedEntities() const
{
    QVariantList result;
    for (const auto& pick : picks_)
        if (pick.target.kind != Target::Kind::None || pick.region.closed) result.append(describe(pick));
    return result;
}

void SheetMeasure::clearPicks()
{
    picks_.clear();
    text_.clear();
    refusal_.clear();
    refresh();
}

void SheetMeasure::removePick(const int index)
{
    if (index < 0 || index >= static_cast<int>(picks_.size())) return;
    picks_.erase(picks_.begin() + index);
    refresh();
}

void SheetMeasure::copyResult() const
{
    auto* clipboard = QGuiApplication::clipboard();
    if (!clipboard || outcome_.value.number.isEmpty()) return;
    if (!text_.isEmpty()) {
        clipboard->setText(text_);
        return;
    }
    QStringList lines{outcome_.title + QStringLiteral(": ") + outcome_.value.text()};
    for (const auto& entry : outcome_.details) {
        const auto map = entry.toMap();
        lines += map.value(QStringLiteral("label")).toString() + QStringLiteral(": ") + map.value(QStringLiteral("value")).toString();
    }
    clipboard->setText(lines.join(QLatin1Char('\n')));
}

// --- results kept in the view -----------------------------------------------------------------

void SheetMeasure::pinResult()
{
    if (!canPin()) return;
    static const QStringList colors{QStringLiteral("amber"), QStringLiteral("blue"), QStringLiteral("teal"),
                                    QStringLiteral("rose"), QStringLiteral("violet"), QStringLiteral("slate")};
    const auto color = colors.at(pinCounter_ % colors.size());
    pins_.push_back({QStringLiteral("pin-%1").arg(++pinCounter_), color, {}, mode_, picks_, outcome_, scene_});
    emit pinnedChanged();
    clearPicks();
}

SheetMeasure::Pin* SheetMeasure::pin(const QString& id)
{
    const auto it = std::find_if(pins_.begin(), pins_.end(), [&](const Pin& p) { return p.id == id; });
    return it == pins_.end() ? nullptr : &*it;
}

void SheetMeasure::unpin(const QString& id)
{
    std::erase_if(pins_, [&](const Pin& p) { return p.id == id; });
    emit pinnedChanged();
}

void SheetMeasure::clearPinned()
{
    std::erase_if(pins_, [&](const Pin& p) { return scene_ && p.scene->page == scene_->page; });
    emit pinnedChanged();
}

void SheetMeasure::setPinColor(const QString& id, const QString& color)
{
    if (auto* found = pin(id)) found->color = color;
    emit pinnedChanged();
}

void SheetMeasure::setPinOffset(const QString& id, const double x, const double y)
{
    if (auto* found = pin(id)) found->offset = {x, y};
    emit pinnedChanged();
}

std::vector<const SheetMeasure::Pin*> SheetMeasure::pinsShown() const
{
    std::vector<const Pin*> result;
    for (const auto& pin : pins_)
        if (scene_ && pin.scene->page == scene_->page) result.push_back(&pin);
    return result;
}

QVariantList SheetMeasure::pinnedResults() const
{
    QVariantList result;
    for (const auto* pin : pinsShown()) {
        const auto at = tagAt(pin->picks, pin->outcome).value_or(Vec{});
        result.append(QVariantMap{{QStringLiteral("id"), pin->id}, {QStringLiteral("title"), pin->outcome.title}, {QStringLiteral("text"), pin->outcome.value.text()},
                                  {QStringLiteral("color"), pin->color}, {QStringLiteral("offset"), pin->offset}, {QStringLiteral("point"), QPointF(at.x, at.y)}});
    }
    return result;
}

// --- what it is on ----------------------------------------------------------------------------

void SheetMeasure::setPage(std::shared_ptr<const Scene> scene, const Shown* shown)
{
    const auto samePage = page_ && scene && page_->page == scene->page;
    page_ = std::move(scene);
    shown_ = shown;
    if (!samePage) picks_.clear();
    freshen(true);
    // Pins from before a restart, measured again now that their page is here.
    QVariantList later;
    for (const auto& entry : std::exchange(waiting_, {})) {
        const auto map = entry.toMap();
        if (!scene_ || map.value(QStringLiteral("page")).toULongLong() != scene_->page) {
            later.append(entry);
            continue;
        }
        Pin pin;
        pin.id = QStringLiteral("pin-%1").arg(++pinCounter_);
        pin.color = map.value(QStringLiteral("color")).toString();
        pin.offset = {map.value(QStringLiteral("dx")).toDouble(), map.value(QStringLiteral("dy")).toDouble()};
        pin.mode = map.value(QStringLiteral("mode")).toString();
        pin.scene = scene_;
        for (const auto& part : map.value(QStringLiteral("picks")).toList()) {
            const auto values = part.toMap();
            const Vec at{values.value(QStringLiteral("x")).toDouble(), values.value(QStringLiteral("y")).toDouble()};
            const auto kind = values.value(QStringLiteral("kind")).toString();
            Pick pick;
            if (kind == QStringLiteral("area")) {
                pick.added = values.value(QStringLiteral("added")).toBool();
                pick.region = regionAt(pick.added ? *scene_ : *page_, *shown_, at);
                pick.target.at = at;
            } else if (const auto note = values.value(QStringLiteral("note")).toUInt(); note != 0) {
                const auto it = std::find(ids_.begin(), ids_.end(), note);
                const auto part = values.value(QStringLiteral("part")).toUInt();
                if (it == ids_.end()) continue;
                const auto item = static_cast<std::uint32_t>(page_->items.size() + static_cast<std::size_t>(it - ids_.begin()));
                if (part >= scene_->items[item].count) continue;
                const auto prim = scene_->items[item].first + part;
                if (kind == QStringLiteral("point")) {
                    pick.target = targetOf(at, scaleIn(*scene_, scene_->items[item].view));
                    pick.target.item = item;
                    pick.target.prim = prim;
                    pick.snap = static_cast<SnapKind>(std::clamp(values.value(QStringLiteral("snap")).toInt(), 0, static_cast<int>(SnapKind::On)));
                } else {
                    pick.target = targetOf(*scene_, Hit{item, prim, at, 0});
                }
                pick.note = note;
                pick.part = part;
            } else if (kind == QStringLiteral("point")) {
                pick.target = targetOf(at, values.value(QStringLiteral("scale")).toDouble());
                pick.free = true;
            } else {
                const auto item = values.value(QStringLiteral("item")).toUInt();
                const auto prim = values.value(QStringLiteral("prim")).toUInt();
                if (item >= page_->items.size() || prim >= page_->prims.size()) continue;
                pick.target = targetOf(*scene_, Hit{item, prim, at, 0});
            }
            pin.picks.push_back(std::move(pick));
        }
        pin.outcome = evaluate(*pin.scene, pin.mode, pin.picks);
        if (pin.outcome.valid) pins_.push_back(std::move(pin));
    }
    waiting_ = std::move(later);
    hoverNothing();
    clearPicks();
    emit pinnedChanged();
}

void SheetMeasure::setScene(std::shared_ptr<const Scene> scene)
{
    page_ = std::move(scene);
    freshen(true);
}

void SheetMeasure::setAdded(std::function<std::vector<Note>()> added, NoteStyle style)
{
    added_ = std::move(added);
    style_ = std::move(style);
}

void SheetMeasure::addedChanged()
{
    stale_ = true;
    // Only when something measured may be on it; else when the pointer is next over the page.
    const auto on = [](const Pick& pick) { return pick.note != 0 || pick.added; };
    if (std::any_of(picks_.begin(), picks_.end(), on) || std::any_of(pins_.begin(), pins_.end(), [&](const Pin& p) { return std::any_of(p.picks.begin(), p.picks.end(), on); })) freshen();
}

// Puts what was added and the page together again, and what is measured on that.
void SheetMeasure::freshen(const bool anyway)
{
    if (!stale_ && !anyway) return;
    stale_ = false;
    auto notes = page_ && added_ ? added_() : std::vector<Note>{};
    if (!anyway && notes == addedNow_) return;
    const auto before = scene_;
    addedNow_ = std::move(notes);
    ids_.clear();
    both_.reset();
    scene_ = page_;
    if (!addedNow_.empty()) {
        both_ = std::make_shared<Scene>(*page_);
        ids_ = addNotes(*both_, addedNow_, *page_, style_);
        scene_ = both_;
    }
    if (!scene_) return;
    const auto had = picks_.size();
    if (before && before->page == scene_->page) std::erase_if(picks_, [&](Pick& pick) { return !follow(pick, *before); });
    else picks_.clear();
    auto any = false;
    std::erase_if(pins_, [&](Pin& pin) {
        if (pin.scene->page != scene_->page) return false;
        any = true;
        const auto old = std::exchange(pin.scene, scene_);
        if (!std::all_of(pin.picks.begin(), pin.picks.end(), [&](Pick& pick) { return follow(pick, *old); })) return true;
        pin.outcome = evaluate(*scene_, pin.mode, pin.picks);
        return !pin.outcome.valid;
    });
    hoverNothing();
    if (had > 0) refresh();
    if (any) emit pinnedChanged();
}

// The same place on the same thing as it is now; no, when that is gone.
bool SheetMeasure::follow(Pick& pick, const Scene& before) const
{
    if (pick.added) {
        pick.region = regionAt(*scene_, *shown_, pick.target.at);
        return pick.region.closed;
    }
    const auto known = pick.free || pick.target.kind == Target::Kind::None;
    if (known || pick.note == 0) {
        pick.target.scale = pick.target.kind == Target::Kind::None ? pick.target.scale : known ? scaleAt(*page_, pick.target.at) : scaleIn(*scene_, scene_->items[pick.target.item].view);
        return true;
    }
    const auto it = std::find(ids_.begin(), ids_.end(), pick.note);
    if (it == ids_.end() || pick.target.prim >= before.prims.size()) return false;
    const auto item = static_cast<std::uint32_t>(page_->items.size() + static_cast<std::size_t>(it - ids_.begin()));
    const auto& now = scene_->items[item];
    if (pick.part >= now.count) return false;
    const auto index = now.first + pick.part;
    const auto& was = before.prims[pick.target.prim];
    const auto& is = scene_->prims[index];
    if (was.kind != is.kind) return false;
    auto at = pick.target.at;
    if (is.kind == Prim::Kind::Line) {
        const auto d = was.b - was.a;
        at = is.a + (is.b - is.a) * (dot(at - was.a, d) / std::max(dot(d, d), 1e-300));
    } else if (is.kind == Prim::Kind::Arc) {
        const auto size = length(was.u);
        at = is.a + (at - was.a) * (size > 0 ? length(is.u) / size : 1);
    } else if (length(at - primStart(before, was)) <= 1e-9 * primLength(before, was)) {
        at = primStart(*scene_, is);
    } else if (length(at - primEnd(before, was)) <= 1e-9 * primLength(before, was)) {
        at = primEnd(*scene_, is);
    } else {
        at = nearestOn(*scene_, is, at);
    }
    // Where it crosses another is somewhere else once it is moved.
    if (pick.snap == SnapKind::Intersection && length(at - pick.target.at) > 1e-9 * (now.box.width() + now.box.height())) return false;
    if (pick.target.kind == Target::Kind::Point) {
        pick.target = targetOf(at, scaleIn(*scene_, now.view));
        pick.target.item = item;
        pick.target.prim = index;
    } else {
        pick.target = targetOf(*scene_, Hit{item, index, at, 0});
    }
    return true;
}

void SheetMeasure::setUnit(const QString& unit, const double millimetres, const bool known)
{
    unit_ = unit;
    millimetres_ = millimetres;
    unitKnown_ = known;
    refresh();
    for (auto& pin : pins_) pin.outcome = evaluate(*pin.scene, pin.mode, pin.picks);
    if (!pins_.empty()) emit pinnedChanged();
}

void SheetMeasure::remeasure()
{
    const auto again = [](const Scene& scene, std::vector<Pick>& picks) {
        for (auto& pick : picks) {
            const auto view = pick.free || pick.target.kind == Target::Kind::None ? -2 : scene.items[pick.target.item].view;
            const auto scale = view == -2 ? scaleAt(scene, pick.target.at) : scaleIn(scene, view);
            if (pick.region.closed) {
                const auto by = pick.region.scale / scale;
                pick.region.area *= by * by;
                pick.region.perimeter *= by;
            }
            pick.region.scale = scale;
            pick.target.scale = scale;
        }
    };
    if (both_) {
        both_->scale = page_->scale;
        both_->modelScale = page_->modelScale;
    }
    if (scene_) again(*scene_, picks_);
    for (auto& pin : pins_) {
        again(*pin.scene, pin.picks);
        pin.outcome = evaluate(*pin.scene, pin.mode, pin.picks);
    }
    refresh();
    if (!pins_.empty()) emit pinnedChanged();
}

QVariantList SheetMeasure::state() const
{
    auto result = waiting_;
    for (const auto& pin : pins_) {
        QVariantList picks;
        for (const auto& pick : pin.picks) {
            QVariantMap map{{QStringLiteral("x"), pick.target.at.x}, {QStringLiteral("y"), pick.target.at.y}};
            if (pick.target.kind == Target::Kind::None) {
                map[QStringLiteral("kind")] = kArea;
                map[QStringLiteral("added")] = pick.added;
            } else if (pick.target.kind == Target::Kind::Point) {
                map[QStringLiteral("kind")] = kPoint;
                map[QStringLiteral("scale")] = pick.target.scale;
            } else {
                map[QStringLiteral("kind")] = kEdge;
                map[QStringLiteral("item")] = pick.target.item;
                map[QStringLiteral("prim")] = pick.target.prim;
            }
            if (pick.note != 0) {
                map[QStringLiteral("note")] = pick.note;
                map[QStringLiteral("part")] = pick.part;
                map[QStringLiteral("snap")] = static_cast<int>(pick.snap);
            }
            picks.append(map);
        }
        result.append(QVariantMap{{QStringLiteral("page"), static_cast<qulonglong>(pin.scene->page)}, {QStringLiteral("color"), pin.color}, {QStringLiteral("dx"), pin.offset.x()},
                                  {QStringLiteral("dy"), pin.offset.y()}, {QStringLiteral("mode"), pin.mode}, {QStringLiteral("picks"), picks}});
    }
    return result;
}

void SheetMeasure::restoreState(const QVariantList& pins) { waiting_ = pins; }

void SheetMeasure::forgetAll()
{
    pins_.clear();
    waiting_.clear();
    pinCounter_ = 0;
    setPage(nullptr, nullptr);
}

} // namespace loupe::app::sheet
