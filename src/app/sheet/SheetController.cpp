#include "app/sheet/SheetController.h"

#include "app/sheet/DwgConverter.h"

#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QLocale>
#include <QRegularExpression>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace loupe::app::sheet {
namespace {

using namespace loupe::sheet;

struct Unit final {
    const char* key;
    double millimetres;
};
constexpr std::array<Unit, 6> kUnits{{{"mm", 1}, {"cm", 10}, {"m", 1000}, {"in", 25.4}, {"ft", 304.8}, {"µm", 0.001}}};

std::shared_ptr<const PageScene> scenePage(const std::shared_ptr<const Document>& document, const int page)
{
    auto result = std::make_shared<PageScene>();
    result->scene = buildScene(document, static_cast<std::size_t>(page));
    const auto& scene = result->scene;
    for (std::uint32_t i = 0; i < scene.items.size(); ++i) {
        const auto& item = scene.items[i];
        for (auto p = item.first; p < item.first + item.count; ++p) {
            if (scene.prims[p].kind != Prim::Kind::Text) continue;
            const auto& text = scene.texts[scene.prims[p].index];
            // As with everything else, a view on a sheet shows nothing outside itself.
            if (item.view >= 0 && !document->viewports[static_cast<std::size_t>(item.view)].window.contains(text.frame.origin)) continue;
            for (auto& piece : layOut(*document, text)) result->words.push_back({i, std::move(piece)});
        }
    }
    return result;
}

// Whether a dimension's text states a size that is not the one it measures.
bool typedOver(const Document& document, const DimensionInfo& info)
{
    if (info.measured < 0 || info.text.empty() || info.text.find("<>") != std::string::npos) return false;
    Text text;
    text.raw = info.text;
    text.multiline = true;
    auto words = plainText(document, text);
    if (words.isEmpty()) return false;
    const auto& style = document.dimensionStyles[info.style];
    const auto real = info.angular ? info.measured * 180 / std::numbers::pi : info.measured * std::abs(style.lengthFactor);
    static const QRegularExpression number(QStringLiteral("\\d+(?:[.,]\\d+)?|[.,]\\d+"));
    auto any = false;
    for (auto at = number.globalMatch(words); at.hasNext();) {
        auto digits = at.next().captured();
        digits.replace(QLatin1Char(','), QLatin1Char('.'));
        const auto value = digits.toDouble();
        const auto point = digits.indexOf(QLatin1Char('.'));
        const auto places = point < 0 ? 0 : digits.size() - point - 1;
        any = true;
        // Rounded to the places it is written with; in inches too, for a drawing that gives both.
        const auto slack = 0.51 * std::pow(10.0, -static_cast<double>(places)) + real * 1e-9;
        for (const auto as : {real, real / 25.4, real * 25.4})
            if (std::abs(as - value) <= slack) return false;
    }
    return any;
}

} // namespace

// --- layers -----------------------------------------------------------------------------------

SheetLayers::SheetLayers(SheetController& owner)
    : owner_(owner)
{
}

int SheetLayers::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : count(); }

int SheetLayers::hiddenCount() const
{
    return static_cast<int>(std::count_if(rows_.begin(), rows_.end(), [this](const auto layer) { return !owner_.shown_.layers[layer]; }));
}

QHash<int, QByteArray> SheetLayers::roleNames() const { return {{NameRole, "name"}, {ColorRole, "swatch"}, {ShownRole, "shown"}}; }

QVariant SheetLayers::data(const QModelIndex& index, const int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= count()) return {};
    const auto number = rows_[static_cast<std::size_t>(index.row())];
    const auto& layer = owner_.document_->layers[number];
    switch (role) {
    case Qt::DisplayRole:
    case NameRole: {
        Text text;
        text.raw = layer.name;
        return plainText(*owner_.document_, text);
    }
    // None for the colour that is black on white and white on black.
    case ColorRole: return layer.color.kind == Color::Kind::Rgb ? QColor::fromRgb(layer.color.rgb).name() : QString();
    case ShownRole: return owner_.shown_.layers[number] != 0;
    default: return {};
    }
}

void SheetLayers::setShown(const int row, const bool shown)
{
    if (row < 0 || row >= count()) return;
    owner_.shown_.layers[rows_[static_cast<std::size_t>(row)]] = shown ? 1 : 0;
    refresh();
}

void SheetLayers::showOnly(const int row)
{
    if (row < 0 || row >= count()) return;
    for (const auto layer : rows_) owner_.shown_.layers[layer] = 0;
    setShown(row, true);
}

void SheetLayers::showAll()
{
    for (const auto layer : rows_) owner_.shown_.layers[layer] = 1;
    refresh();
}

void SheetLayers::refresh()
{
    if (!rows_.empty()) emit dataChanged(index(0), index(count() - 1), {ShownRole});
    emit changed();
    owner_.clearMeasurement();
    emit owner_.shownChanged();
}

void SheetLayers::reset()
{
    beginResetModel();
    rows_.clear();
    if (owner_.current_) {
        std::vector<char> used(owner_.document_->layers.size(), 0);
        for (const auto& item : owner_.current_->scene.items) used[item.layer] = 1;
        for (std::uint32_t i = 0; i < used.size(); ++i)
            if (used[i]) rows_.push_back(i);
        const auto& layers = owner_.document_->layers;
        std::stable_sort(rows_.begin(), rows_.end(), [&](const auto a, const auto b) { return layers[a].name < layers[b].name; });
    }
    endResetModel();
    emit changed();
}

// --- opening ----------------------------------------------------------------------------------

struct SheetController::Loaded final {
    QString error;
    bool dwg{false};
    std::shared_ptr<const Document> document;
    std::shared_ptr<const PageScene> scene;
    int page{};
};

SheetController::SheetController(QObject* parent)
    : QObject(parent)
{
}

SheetController::~SheetController()
{
    if (cancelled_) *cancelled_ = true;
}

bool SheetController::opens(const QString& path)
{
    const auto suffix = QFileInfo(path).suffix().toLower();
    return suffix == QStringLiteral("dxf") || suffix == QStringLiteral("dwg");
}

void SheetController::close()
{
    if (cancelled_) *cancelled_ = true;
    ++generation_;
    document_.reset();
    current_.reset();
    scenes_.clear();
    views_.clear();
    shown_ = {};
    typedOver_.clear();
    page_ = 0;
    marks_ = {};
    words_.clear();
    result_.clear();
    layers_.reset();
    if (std::exchange(loading_, false)) emit loadingChanged();
    emit pagesChanged();
    emit pageChanged();
    emit resultChanged();
}

void SheetController::open(const QString& path)
{
    close();
    loading_ = true;
    emit loadingChanged();
    cancelled_ = std::make_shared<std::atomic_bool>(false);
    const auto generation = generation_;
    const auto wanted = pendingState_.value(QStringLiteral("page"), -1).toInt();
    auto* watcher = new QFutureWatcher<std::shared_ptr<Loaded>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, generation] {
        watcher->deleteLater();
        if (generation == generation_) finished(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run([path, wanted, cancelled = cancelled_] {
        auto loaded = std::make_shared<Loaded>();
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            loaded->error = tr("Loupe could not read the selected file.");
            return loaded;
        }
        std::string bytes(static_cast<std::size_t>(file.size()), '\0');
        bytes.resize(static_cast<std::size_t>(std::max<qint64>(0, file.read(bytes.data(), file.size()))));
        file.close();
        // By what it is rather than what it is called: a DWG's first bytes are its version.
        std::map<std::string, int> lost;
        loaded->dwg = bytes.size() > 6 && bytes.starts_with("AC10") && bytes.find('\n') > 6;
        if (loaded->dwg) {
            auto converted = dxfFromDwg(path, *cancelled);
            if (*cancelled || !converted.error.isEmpty()) {
                loaded->error = converted.error;
                return loaded;
            }
            bytes = std::move(converted.dxf);
            lost = std::move(converted.lost);
        }
        auto read = readDxf(std::move(bytes));
        if (!read.ok) {
            loaded->error = QString::fromStdString(read.error);
            return loaded;
        }
        for (const auto& [type, count] : lost) read.document.notShown[type] += count;
        if (*cancelled) return loaded;
        loaded->page = wanted >= 0 && wanted < static_cast<int>(read.document.pages.size()) ? wanted : static_cast<int>(read.document.openPage);
        loaded->document = std::make_shared<const Document>(std::move(read.document));
        loaded->scene = scenePage(loaded->document, loaded->page);
        return loaded;
    }));
}

void SheetController::finished(const std::shared_ptr<Loaded>& loaded)
{
    loading_ = false;
    if (!loaded->document) {
        emit loadingChanged();
        emit failed(loaded->error);
        return;
    }
    document_ = loaded->document;
    fromDwg_ = loaded->dwg;
    shown_.layers.clear();
    for (const auto& layer : document_->layers) shown_.layers.push_back(!layer.off && !layer.frozen);
    const auto factor = millimetresPerUnit(document_->insUnits);
    unitKnown_ = false;
    unit_ = document_->measurement == 0 ? QStringLiteral("in") : QStringLiteral("mm");
    for (const auto& unit : kUnits)
        if (factor > 0 && std::abs(unit.millimetres - factor) < 1e-9 * factor) {
            unit_ = QString::fromUtf8(unit.key);
            unitKnown_ = true;
        }
    millimetres_ = unitKnown_ ? factor : unit_ == QStringLiteral("in") ? 25.4 : 1;
    const auto state = std::exchange(pendingState_, {});
    const auto hidden = state.value(QStringLiteral("hidden")).toStringList();
    if (state.contains(QStringLiteral("hidden")))
        for (std::size_t i = 0; i < document_->layers.size(); ++i) shown_.layers[i] = !hidden.contains(QString::fromStdString(document_->layers[i].name));
    if (const auto view = state.value(QStringLiteral("view")).toList(); view.size() == 3)
        views_[loaded->page] = {{view[0].toDouble(), view[1].toDouble()}, view[2].toDouble()};
    emit loadingChanged();
    emit pagesChanged();
    emit unitChanged();
    usePage(loaded->page, loaded->scene);
    emit opened();
}

QVariantMap SheetController::state() const
{
    if (!document_) return pendingState_;
    QStringList hidden;
    for (std::size_t i = 0; i < document_->layers.size(); ++i)
        if (!shown_.layers[i]) hidden += QString::fromStdString(document_->layers[i].name);
    const auto at = view();
    return {{QStringLiteral("page"), page_}, {QStringLiteral("hidden"), hidden}, {QStringLiteral("view"), QVariantList{at.centre.x, at.centre.y, at.scale}}};
}

void SheetController::restoreState(const QVariantMap& state) { pendingState_ = state; }

// --- pages ------------------------------------------------------------------------------------

QVariantList SheetController::pages() const
{
    QVariantList result;
    if (!document_) return result;
    for (const auto& page : document_->pages) {
        const auto name = page.model ? tr("Model") : fromFile(page.name, document_->codepage);
        const auto size = page.paperWidth > 0 && page.paperHeight > 0
            ? QStringLiteral("%1 × %2").arg(std::lround(page.paperWidth)).arg(std::lround(page.paperHeight))
            : QString();
        result.append(QVariantMap{{QStringLiteral("name"), name}, {QStringLiteral("detail"), size}});
    }
    return result;
}

void SheetController::setPage(const int page)
{
    if (!document_ || page == page_ || page < 0 || page >= static_cast<int>(document_->pages.size())) return;
    auto& scene = scenes_[page];
    if (!scene) scene = scenePage(document_, page);
    usePage(page, scene);
}

void SheetController::usePage(const int page, std::shared_ptr<const PageScene> scene)
{
    page_ = page;
    current_ = std::move(scene);
    scenes_[page] = current_;
    typedOver_.clear();
    nextTypedOver_ = 0;
    const auto& shownPage = document_->pages[static_cast<std::size_t>(page)];
    for (auto i = shownPage.firstEntity; i < shownPage.firstEntity + shownPage.entityCount; ++i) {
        const auto dimension = document_->entities[i].dimension;
        if (dimension >= 0 && typedOver(*document_, document_->dimensions[static_cast<std::size_t>(dimension)])) typedOver_.push_back(i);
    }
    layers_.reset();
    clearMeasurement();
    emit pageChanged();
}

SheetController::View SheetController::view() const
{
    const auto it = views_.find(page_);
    return it == views_.end() ? View{} : it->second;
}

void SheetController::setView(const View& view) { views_[page_] = view; }

void SheetController::showNextTypedOver()
{
    if (typedOver_.empty() || !current_) return;
    const auto& box = current_->scene.entityBoxes[typedOver_[nextTypedOver_++ % typedOver_.size()]];
    if (box.valid()) emit goTo((box.minX + box.maxX) / 2, (box.minY + box.maxY) / 2, box.width(), box.height());
}

// What a drawing calls its parts, as a person would.
static QString inWords(const std::string& type, const int count)
{
    if (type == "IMAGE" || type == "OLE2FRAME" || type == "OLEFRAME") return count == 1 ? SheetController::tr("1 picture") : SheetController::tr("%1 pictures").arg(count);
    if (type == "3DSOLID" || type == "BODY" || type == "REGION" || type == "SURFACE") return count == 1 ? SheetController::tr("1 solid") : SheetController::tr("%1 solids").arg(count);
    if (type == "PDFUNDERLAY" || type == "DWFUNDERLAY" || type == "DGNUNDERLAY") return count == 1 ? SheetController::tr("1 linked sheet") : SheetController::tr("%1 linked sheets").arg(count);
    return QStringLiteral("%1 %2").arg(count).arg(QString::fromStdString(type));
}

QStringList SheetController::notes() const
{
    QStringList result;
    if (!document_) return result;
    if (document_->truncated) result += tr("The file ends too early. What could be read is shown.");
    if (!document_->notShown.empty()) {
        QStringList kinds;
        for (const auto& [type, count] : document_->notShown) kinds += inWords(type, count);
        result += tr("Not shown: %1").arg(kinds.join(QStringLiteral(", ")));
    }
    return result;
}

void SheetController::setUnit(const QString& unit)
{
    for (const auto& known : kUnits) {
        if (unit != QString::fromUtf8(known.key) || (unit == unit_ && unitKnown_)) continue;
        unit_ = unit;
        millimetres_ = known.millimetres;
        unitKnown_ = true;
        updateResult();
        emit unitChanged();
        emit unitChosen(unit);
    }
}

// --- measuring --------------------------------------------------------------------------------

std::optional<Target> SheetController::targetAt(const Vec at, const double tolerance, SnapKind& snapped) const
{
    snapped = SnapKind::None;
    if (!current_) return std::nullopt;
    const auto& scene = current_->scene;
    // A point wins close by; the middle of a line only very close, or the line could not be had.
    const auto point = snap(scene, shown_, at, tolerance, false);
    const auto reach = point.kind == SnapKind::Middle ? tolerance * 0.5 : tolerance;
    if (point.kind != SnapKind::None && length(point.at - at) <= reach) {
        snapped = point.kind;
        const auto view = scene.items[point.item].view;
        return targetOf(point.at, view < 0 ? 1 : document_->viewports[static_cast<std::size_t>(view)].scale);
    }
    const auto hit = pick(scene, shown_, at, tolerance);
    if (!hit) return std::nullopt;
    const auto target = targetOf(scene, *hit);
    return target.kind == Target::Kind::None ? std::nullopt : std::optional(target);
}

void SheetController::hoverAt(const Vec at, const double tolerance)
{
    marks_.hover = targetAt(at, tolerance, marks_.snap);
    emit marksChanged();
}

void SheetController::hoverNothing()
{
    if (!marks_.hover) return;
    marks_.hover.reset();
    marks_.snap = SnapKind::None;
    emit marksChanged();
}

void SheetController::clickAt(const Vec at, const double tolerance)
{
    if (!current_) return;
    SnapKind snapped{};
    const auto target = targetAt(at, tolerance, snapped);
    marks_.region = {};
    words_.clear();
    if (target) {
        if (marks_.picks.size() >= 2) marks_.picks.clear();
        // The same one again lets go of it.
        const auto again = !marks_.picks.empty() && marks_.picks.back().kind == target->kind
            && (target->kind == Target::Kind::Point ? length(marks_.picks.back().at - target->at) <= tolerance * 1e-3 : marks_.picks.back().prim == target->prim);
        if (again) marks_.picks.pop_back();
        else marks_.picks.push_back(*target);
    } else {
        marks_.picks.clear();
        const auto hit = pick(current_->scene, shown_, at, tolerance);
        const auto& scene = current_->scene;
        if (hit && scene.prims[hit->prim].kind == Prim::Kind::Text) words_ = plainText(*document_, scene.texts[scene.prims[hit->prim].index]);
        else marks_.region = regionAt(scene, shown_, at);
    }
    updateResult();
}

void SheetController::clearMeasurement()
{
    marks_ = {};
    words_.clear();
    updateResult();
}

QString SheetController::formatted(const Value& value) const
{
    // Exact to a micrometre, without zeros that say nothing.
    const auto number = [](const double amount, const int places) {
        auto text = QLocale::c().toString(amount, 'f', places);
        text.remove(QLatin1Char(','));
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
    case Quantity::Angle: return number(value.value * 180 / std::numbers::pi, 3) + QStringLiteral("°");
    case Quantity::Area: return number(value.value * length * length, inches ? 4 : 2) + QLatin1Char(' ') + name + QStringLiteral("²");
    case Quantity::Length: break;
    }
    return number(value.value * length, inches ? 4 : 3) + QLatin1Char(' ') + name;
}

void SheetController::updateResult()
{
    static const QHash<QByteArrayView, const char*> names{
        {"Length", QT_TR_NOOP("Length")}, {"Diameter", QT_TR_NOOP("Diameter")}, {"Radius", QT_TR_NOOP("Radius")}, {"Distance", QT_TR_NOOP("Distance")},
        {"Angle", QT_TR_NOOP("Angle")}, {"Other side", QT_TR_NOOP("Other side")}, {"Centre to centre", QT_TR_NOOP("Centre to centre")},
        {"Wall", QT_TR_NOOP("Wall")}, {"Gap", QT_TR_NOOP("Gap")}, {"Area", QT_TR_NOOP("Area")}, {"Perimeter", QT_TR_NOOP("Perimeter")},
        {"Circumference", QT_TR_NOOP("Circumference")}, {"Angle to X", QT_TR_NOOP("Angle to X")}, {"Arc angle", QT_TR_NOOP("Arc angle")},
        {"Arc length", QT_TR_NOOP("Arc length")}, {"Centre to line", QT_TR_NOOP("Centre to line")}, {"Whole length", QT_TR_NOOP("Whole length")},
        {"Whole perimeter", QT_TR_NOOP("Whole perimeter")}};
    const auto nameOf = [&](const std::string_view label) {
        const auto key = QByteArrayView(label.data(), static_cast<qsizetype>(label.size()));
        const auto it = names.constFind(key);
        return it == names.cend() ? QString::fromUtf8(key) : tr(*it);
    };
    marks_.measurement = {};
    result_.clear();
    if (marks_.picks.size() == 1) marks_.measurement = measure(current_->scene, marks_.picks.front());
    if (marks_.picks.size() == 2) marks_.measurement = measure(marks_.picks[0], marks_.picks[1]);
    const auto& m = marks_.measurement;
    const auto& region = marks_.region;
    QVariantList details;
    const auto detail = [&](const QString& label, const QString& value) {
        details.append(QVariantMap{{QStringLiteral("label"), label}, {QStringLiteral("value"), value}});
    };
    if (m.valid) {
        for (const auto& value : m.details) detail(nameOf(value.label), formatted(value));
        result_ = {{QStringLiteral("title"), nameOf(m.main.label)}, {QStringLiteral("value"), formatted(m.main)}};
        if (m.onSheet) result_[QStringLiteral("warning")] = tr("Between views of different scales, so this is the distance on the sheet.");
        else if (marks_.picks.size() == 1) result_[QStringLiteral("hint")] = tr("Click another to measure between them.");
    } else if (!marks_.picks.empty()) {
        result_ = {{QStringLiteral("title"), marks_.picks.size() == 1 ? tr("Point") : tr("Nothing to measure between these")}, {QStringLiteral("value"), QString()}};
        if (marks_.picks.size() == 1) result_[QStringLiteral("hint")] = tr("Click another point, line or circle to measure to it.");
    } else if (region.closed) {
        result_ = {{QStringLiteral("title"), tr("Area")}, {QStringLiteral("value"), formatted({"Area", Quantity::Area, region.area})}};
        detail(tr("Perimeter"), formatted({"Perimeter", Quantity::Length, region.perimeter}));
        if (region.holes > 0) detail(tr("Holes taken out"), QString::number(region.holes));
    } else if (!region.gaps.empty()) {
        result_ = {{QStringLiteral("title"), tr("Not a closed shape")}, {QStringLiteral("value"), QString()}};
        auto widest = 0.0;
        for (const auto& [from, to] : region.gaps) widest = std::max(widest, length(to - from));
        detail(tr("Gaps"), QString::number(region.gaps.size()));
        detail(tr("Widest gap"), formatted({"Gap", Quantity::Length, widest / region.scale}));
    } else if (!words_.isEmpty()) {
        result_ = {{QStringLiteral("title"), tr("Text")}, {QStringLiteral("value"), words_}};
    }
    if (!result_.isEmpty() && !unitKnown_ && !result_.value(QStringLiteral("value")).toString().isEmpty() && words_.isEmpty())
        result_[QStringLiteral("warning")] = tr("The file does not say its unit: %1 is assumed.").arg(unit_);
    if (!details.isEmpty()) result_[QStringLiteral("details")] = details;
    emit resultChanged();
    emit marksChanged();
}

} // namespace loupe::app::sheet
