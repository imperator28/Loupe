#include "app/sheet/SheetController.h"

#include "app/sheet/DwgConverter.h"
#include "app/sheet/SheetExport.h"

#include <QClipboard>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QJsonArray>
#include <QLocale>
#include <QMimeData>
#include <QRegularExpression>
#include <QSaveFile>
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

std::shared_ptr<PageScene> scenePage(const std::shared_ptr<const Document>& document, const int page, const LayerEdits& layers = {})
{
    auto result = std::make_shared<PageScene>();
    result->scene = buildScene(document, static_cast<std::size_t>(page), layers);
    const auto& scene = result->scene;
    std::vector<Quad> quads(scene.texts.size()); // nothing where nothing is drawn
    for (std::uint32_t i = 0; i < scene.items.size(); ++i) {
        const auto& item = scene.items[i];
        for (auto p = item.first; p < item.first + item.count; ++p) {
            if (scene.prims[p].kind != Prim::Kind::Text) continue;
            const auto& text = scene.texts[scene.prims[p].index];
            // As with everything else, a view on a sheet shows nothing outside itself.
            if (item.view >= 0 && !document->viewports[static_cast<std::size_t>(item.view)].window.contains(text.frame.origin)) continue;
            auto pieces = layOut(*document, text);
            quads[scene.prims[p].index] = quadOf(text, pieces);
            for (auto& piece : pieces) result->words.push_back({i, std::move(piece)});
        }
    }
    setTextQuads(result->scene, std::move(quads));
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

QHash<int, QByteArray> SheetLayers::roleNames() const { return {{NameRole, "name"}, {ColorRole, "swatch"}, {ShownRole, "shown"}, {NumberRole, "number"}, {LineRole, "line"}, {FixedRole, "fixed"}}; }

QString SheetLayers::nameOf(const std::uint32_t layer) const
{
    const auto& edits = owner_.layersDrawn_.layers;
    if (layer < edits.size() && !edits[layer].name.empty()) return QString::fromStdString(edits[layer].name);
    if (layer >= owner_.document_->layers.size()) return {};
    Text text;
    text.raw = owner_.document_->layers[layer].name;
    return plainText(*owner_.document_, text);
}

QVariant SheetLayers::data(const QModelIndex& index, const int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= count()) return {};
    const auto number = rows_[static_cast<std::size_t>(index.row())];
    const auto& edits = owner_.layersDrawn_.layers;
    const auto& file = owner_.document_->layers;
    const auto color = number < edits.size() ? edits[number].color : file[number].color;
    switch (role) {
    case Qt::DisplayRole:
    case NameRole: return nameOf(number);
    // None for the colour that is black on white and white on black.
    case ColorRole: return color.kind == Color::Kind::Rgb ? QColor::fromRgb(color.rgb).name() : QString();
    case ShownRole: return owner_.shown_.layers[number] != 0;
    case NumberRole: return static_cast<int>(number);
    case LineRole: {
        const auto lines = lineNumbers();
        const auto it = std::find(lines.begin(), lines.end(), number < edits.size() ? edits[number].linetype : file[number].linetype);
        return it == lines.end() ? 0 : static_cast<int>(it - lines.begin());
    }
    // CAD makes these itself, or takes them from another file.
    case FixedRole: return number == 0 || nameOf(number).compare(QStringLiteral("Defpoints"), Qt::CaseInsensitive) == 0 || nameOf(number).contains(QLatin1Char('|'));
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
    owner_.measure_.clearPicks();
    emit owner_.shownChanged();
}

void SheetLayers::reset(const bool keep)
{
    std::vector<std::uint32_t> rows;
    if (owner_.current_) {
        const auto& edits = owner_.layersDrawn_.layers;
        std::vector<char> used(std::max(owner_.document_->layers.size(), edits.size()), 0);
        for (const auto& item : owner_.current_->scene.items) used[item.layer] = 1;
        if (keep)
            for (const auto row : rows_)
                if (row < used.size()) used[row] = 1;
        for (auto i = owner_.document_->layers.size(); i < used.size(); ++i) used[i] = 1;
        for (std::uint32_t i = 0; i < used.size(); ++i)
            if (used[i] && !(i < edits.size() && edits[i].removed)) rows.push_back(i);
        std::vector<QString> names;
        for (std::uint32_t i = 0; i < used.size(); ++i) names.push_back(nameOf(i));
        std::stable_sort(rows.begin(), rows.end(), [&](const auto a, const auto b) { return names[a] < names[b]; });
    }
    if (keep && rows == rows_) {
        // The same rows, so that what is open on one of them stays open.
        if (!rows_.empty()) emit dataChanged(index(0), index(count() - 1));
    } else {
        beginResetModel();
        rows_ = std::move(rows);
        endResetModel();
    }
    emit changed();
}

int SheetLayers::rowOf(const int layer) const
{
    const auto it = std::find(rows_.begin(), rows_.end(), static_cast<std::uint32_t>(layer));
    return it == rows_.end() ? -1 : static_cast<int>(it - rows_.begin());
}

std::vector<std::int32_t> SheetLayers::lineNumbers() const
{
    std::vector<std::int32_t> result{0};
    if (!owner_.document_) return result;
    for (std::size_t i = 1; i < owner_.document_->linetypes.size(); ++i)
        if (!owner_.document_->linetypes[i].dashes.empty()) result.push_back(static_cast<std::int32_t>(i));
    return result;
}

QStringList SheetLayers::lines() const
{
    QStringList result;
    for (const auto number : lineNumbers()) {
        if (number == 0) {
            result += tr("Continuous");
            continue;
        }
        Text text;
        text.raw = owner_.document_->linetypes[static_cast<std::size_t>(number)].name;
        const auto name = plainText(*owner_.document_, text);
        result += text.raw == "DASHED" ? tr("Dashed") : text.raw == "HIDDEN" ? tr("Hidden") : text.raw == "CENTER" ? tr("Center") : name;
    }
    return result;
}

int SheetLayers::drawnOn() const { return owner_.edit_.drawnOn(); }
void SheetLayers::setDrawnOn(const int layer)
{
    owner_.edit_.setDrawnOn(layer);
    emit changed();
}

int SheetLayers::add()
{
    if (!owner_.current_) return -1;
    auto layers = owner_.edit_.layers();
    const auto taken = [&](const QString& name) {
        for (std::uint32_t i = 0; i < layers.size(); ++i)
            if (!layers[i].removed && nameOf(i).compare(name, Qt::CaseInsensitive) == 0) return true;
        return false;
    };
    auto name = tr("New layer");
    for (int i = 2; taken(name); ++i) name = tr("New layer %1").arg(i);
    const auto number = static_cast<int>(layers.size());
    layers.push_back({name.toStdString(), {Color::Kind::Foreground, 0}, 0, false});
    owner_.edit_.setLayers(std::move(layers));
    setDrawnOn(number);
    return number;
}

QString SheetLayers::rename(const int layer, const QString& to)
{
    const auto name = to.trimmed();
    auto layers = owner_.edit_.layers();
    if (layer < 0 || layer >= static_cast<int>(layers.size()) || name == nameOf(static_cast<std::uint32_t>(layer))) return {};
    if (name.isEmpty()) return tr("A layer needs a name.");
    static const QRegularExpression forbidden(QStringLiteral("[<>/\\\\\":;?*|,=`\\x00-\\x1f]"));
    if (name.contains(forbidden)) return tr("A layer's name cannot have any of < > / \\ \" : ; ? * | , = `");
    if (name.size() > 255) return tr("That name is too long.");
    for (std::uint32_t i = 0; i < layers.size(); ++i)
        if (static_cast<int>(i) != layer && !layers[i].removed && nameOf(i).compare(name, Qt::CaseInsensitive) == 0) return tr("There is already a layer named %1.").arg(nameOf(i));
    layers[static_cast<std::size_t>(layer)].name = name.toStdString();
    owner_.edit_.setLayers(std::move(layers));
    return {};
}

void SheetLayers::change(const QVariantList& which, const std::function<void(LayerEdit&)>& how)
{
    auto layers = owner_.edit_.layers();
    for (const auto& one : which)
        if (const auto i = one.toInt(); i >= 0 && i < static_cast<int>(layers.size())) how(layers[static_cast<std::size_t>(i)]);
    owner_.edit_.setLayers(std::move(layers));
}

void SheetLayers::setColor(const QVariantList& layers, const QString& color)
{
    const QColor named(color);
    change(layers, [&](LayerEdit& layer) { layer.color = named.isValid() ? Color{Color::Kind::Rgb, named.rgb() & 0xFFFFFFu} : Color{Color::Kind::Foreground, 0}; });
}

void SheetLayers::setLine(const QVariantList& layers, const int line)
{
    const auto numbers = lineNumbers();
    if (line < 0 || line >= static_cast<int>(numbers.size())) return;
    change(layers, [&](LayerEdit& layer) { layer.linetype = numbers[static_cast<std::size_t>(line)]; });
}

void SheetLayers::remove(const QVariantList& layers)
{
    std::vector<std::uint32_t> gone;
    for (const auto& one : layers)
        if (const auto row = rowOf(one.toInt()); row >= 0 && !data(index(row), FixedRole).toBool()) gone.push_back(one.toUInt());
    owner_.edit_.removeLayers(gone);
}

void SheetLayers::moveSelectionTo(const int layer)
{
    if (layer >= 0) owner_.edit_.moveSelectionTo(static_cast<std::uint32_t>(layer));
}
void SheetLayers::selectOn(const int layer)
{
    if (layer >= 0) owner_.edit_.selectLayer(static_cast<std::uint32_t>(layer));
}

// --- opening ----------------------------------------------------------------------------------

struct SheetController::Loaded final {
    QString error;
    bool dwg{false};
    std::shared_ptr<const Document> document;
    std::shared_ptr<PageScene> scene;
    int page{};
};

SheetController::SheetController(QObject* parent)
    : QObject(parent)
{
    measure_.setWords([this](const Text& text) { return plainText(*document_, text); });
    connect(&edit_, &SheetEdit::removedChanged, this, [this] {
        measure_.clearPicks();
        emit shownChanged();
    });
    connect(&edit_, &SheetEdit::changed, this, &SheetController::showLayers);
    connect(&edit_, &SheetEdit::changed, this, &SheetController::editsChanged);
    measure_.setAdded([this] { return current_ && !edit_.showOriginal() ? edit_.notesOf(current_->scene.page) : std::vector<Note>{}; }, edit_.style());
    connect(&edit_, &SheetEdit::changed, &measure_, &SheetMeasure::addedChanged);
    connect(this, &SheetController::shownChanged, &measure_, &SheetMeasure::addedChanged);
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
    layersDrawn_ = {};
    typedOver_.clear();
    page_ = 0;
    measure_.forgetAll();
    edit_.forgetAll();
    scales_.clear();
    layers_.reset();
    if (std::exchange(loading_, false)) emit loadingChanged();
    emit pagesChanged();
    emit pageChanged();
}

void SheetController::open(const QString& path)
{
    close();
    path_ = path;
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
    measure_.setUnit(unit_, millimetres_, unitKnown_);
    edit_.setUnit(unit_, millimetres_);
    setDecimals();
    const auto edits = std::exchange(pendingEdits_, {});
    const auto scales = edits.value(QStringLiteral("scales")).toObject();
    for (auto it = scales.begin(); it != scales.end(); ++it)
        if (it.value().toDouble() > 0) scales_[it.key().toInt()] = it.value().toDouble();
    edit_.fromJson(edits, *document_);
    const auto layers = edit_.layersShown().layers;
    shown_.layers.resize(std::max(shown_.layers.size(), layers.size()), 1);
    const auto keptName = [&](const std::size_t i) { return i < document_->layers.size() ? document_->layers[i].name : layers[i].name; };
    const auto state = std::exchange(pendingState_, {});
    const auto hidden = state.value(QStringLiteral("hidden")).toStringList();
    if (state.contains(QStringLiteral("hidden")))
        for (std::size_t i = 0; i < shown_.layers.size(); ++i) shown_.layers[i] = !hidden.contains(QString::fromStdString(keptName(i)));
    if (const auto view = state.value(QStringLiteral("view")).toList(); view.size() == 3)
        views_[loaded->page] = {{view[0].toDouble(), view[1].toDouble()}, view[2].toDouble()};
    measure_.restoreState(state.value(QStringLiteral("pins")).toList());
    edit_.setSizeUnit(state.value(QStringLiteral("sizesIn")).toString());
    emit loadingChanged();
    emit pagesChanged();
    emit unitChanged();
    usePage(loaded->page, loaded->scene);
    showLayers();
    emit opened();
}

QVariantMap SheetController::state() const
{
    if (!document_) return pendingState_;
    QStringList hidden;
    const auto& layers = layersDrawn_.layers;
    for (std::size_t i = 0; i < shown_.layers.size(); ++i)
        if (!shown_.layers[i] && (i < document_->layers.size() || i < layers.size())) hidden += QString::fromStdString(i < document_->layers.size() ? document_->layers[i].name : layers[i].name);
    const auto at = view();
    return {{QStringLiteral("page"), page_}, {QStringLiteral("hidden"), hidden}, {QStringLiteral("view"), QVariantList{at.centre.x, at.centre.y, at.scale}},
            {QStringLiteral("pins"), measure_.state()}, {QStringLiteral("sizesIn"), edit_.sizeUnit() == unit_ ? QString() : edit_.sizeUnit()}};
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
    if (!scene) scene = scenePage(document_, page, layersDrawn_);
    usePage(page, scene);
}

void SheetController::usePage(const int page, std::shared_ptr<PageScene> scene)
{
    page_ = page;
    current_ = scene;
    scenes_[page] = std::move(scene);
    applyScales();
    typedOver_.clear();
    nextTypedOver_ = 0;
    const auto& shownPage = document_->pages[static_cast<std::size_t>(page)];
    for (auto i = shownPage.firstEntity; i < shownPage.firstEntity + shownPage.entityCount; ++i) {
        const auto dimension = document_->entities[i].dimension;
        if (dimension >= 0 && typedOver(*document_, document_->dimensions[static_cast<std::size_t>(dimension)])) typedOver_.push_back(i);
    }
    layers_.reset();
    edit_.setPage({current_, &current_->scene}, &shown_);
    measure_.setPage({current_, &current_->scene}, &shown_);
    emit scaleChanged();
    emit pageChanged();
}

// The page again as its layers are now. Only how things are drawn changes, not what they are or
// where, so the view, the selection and what is measured stay.
void SheetController::showLayers()
{
    if (!current_) return;
    auto layers = edit_.layersShown();
    if (layers == layersDrawn_) return;
    layersDrawn_ = std::move(layers);
    shown_.layers.resize(std::max(shown_.layers.size(), layersDrawn_.layers.size()), 1);
    shown_.gone.clear();
    for (const auto& layer : layersDrawn_.layers) shown_.gone.push_back(layer.removed ? 1 : 0);
    auto next = std::make_shared<PageScene>();
    next->scene = buildScene(document_, static_cast<std::size_t>(page_), layersDrawn_);
    next->words = current_->words;
    setTextQuads(next->scene, current_->scene.textQuads);
    scenes_.clear();
    scenes_[page_] = next;
    current_ = std::move(next);
    applyScales();
    edit_.setScene({current_, &current_->scene});
    measure_.setScene({current_, &current_->scene});
    layers_.reset(true);
    emit shownChanged();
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
        measure_.setUnit(unit_, millimetres_, unitKnown_);
        edit_.setUnit(unit_, millimetres_);
        setDecimals();
        emit unitChanged();
        emit unitChosen(unit);
    }
}

// --- scale ------------------------------------------------------------------------------------

double SheetController::scale() const { return current_ ? current_->scene.scale : 1; }

void SheetController::applyScales()
{
    const auto of = [this](const std::size_t page) {
        const auto it = scales_.find(static_cast<int>(page));
        return it == scales_.end() ? document_->pages[page].scale : it->second;
    };
    for (auto& [page, scene] : scenes_) {
        if (!scene) continue;
        scene->scene.scale = of(static_cast<std::size_t>(page));
        if (document_->pages.front().model) scene->scene.modelScale = of(0);
    }
}

void SheetController::setScale(const double scale)
{
    if (!current_ || !(scale > 1e-7) || scale > 1e7 || std::abs(scale - this->scale()) <= 1e-12 * scale) return;
    const auto before = this->scale();
    if (std::abs(scale - document_->pages[static_cast<std::size_t>(page_)].scale) <= 1e-9 * scale) scales_.erase(page_);
    else scales_[page_] = scale;
    applyScales();
    edit_.rescale(before, scale);
    measure_.remeasure();
    emit scaleChanged();
    emit editsChanged();
}

QString SheetController::scaleNote() const
{
    if (!current_) return {};
    const auto& page = document_->pages[static_cast<std::size_t>(page_)];
    if (scales_.contains(page_) || !page.scaleFromDimensions) return {};
    if (!page.otherScales.empty()) return tr("Some dimensions here use another scale. Check a size you know.");
    return std::abs(page.scale - 1) > 1e-9 ? tr("From the drawing's dimensions.") : QString();
}

void SheetController::setScaleFromLength(const double length)
{
    const auto& outcome = measure_.outcome();
    const auto now = outcome.value.number.toDouble();
    if (!current_ || !outcome.valid || !(length > 0) || !(now > 0)) return;
    // Measured twice as long as it is: drawn twice as large as was thought.
    auto scale = this->scale() * now / length;
    // A length read off a drawing is rounded; the scale meant is a whole one.
    for (const auto whole : {std::round(scale), 1 / std::max(1.0, std::round(1 / scale))})
        if (whole > 0 && std::abs(scale - whole) < 2e-3 * whole) scale = whole;
    setScale(scale);
}

void SheetController::setDecimals() { edit_.setDecimals(unit_ == QStringLiteral("in") || unit_ == QStringLiteral("m") || unit_ == QStringLiteral("ft") ? 3 : 2); }

// --- kept with the file, and other files --------------------------------------------------------

QJsonObject SheetController::edits() const
{
    if (!document_) return {};
    auto result = edit_.toJson(*document_);
    if (!scales_.empty()) {
        QJsonObject scales;
        for (const auto& [page, scale] : scales_) scales[QString::number(page)] = scale;
        result[QStringLiteral("scales")] = scales;
    }
    return result;
}

SheetPrint SheetController::print(const int page, const std::shared_ptr<const PageScene>& scene) const
{
    SheetPrint print;
    print.page = scene;
    print.shown = shown_;
    print.shown.removed = edit_.showOriginal() ? std::vector<char>{} : edit_.removedFlags();
    print.style = edit_.style();
    if (!edit_.showOriginal()) print.notes = edit_.notesOf(static_cast<std::size_t>(page));
    return print;
}

QUrl SheetController::suggestedFile(const QString& suffix) const
{
    const QFileInfo source(path_);
    const auto name = suffix == QStringLiteral("dxf") || edit_.edited() ? tr("%1 edited").arg(source.completeBaseName()) : source.completeBaseName();
    return QUrl::fromLocalFile(source.absolutePath() + QLatin1Char('/') + name + QLatin1Char('.') + suffix);
}

void SheetController::run(const QUrl& to, std::function<QString()> work)
{
    if (exporting_) return;
    const auto target = to.toLocalFile();
    // The file that was opened stays as it is.
    if (QFileInfo(target).exists() && QFileInfo(target).canonicalFilePath() == QFileInfo(path_).canonicalFilePath()) {
        emit exported(false, tr("That is the file that is open, which Loupe does not change. Choose another name."), to);
        return;
    }
    exporting_ = true;
    emit exportingChanged();
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, to, target] {
        watcher->deleteLater();
        exporting_ = false;
        emit exportingChanged();
        const auto error = watcher->result();
        emit exported(error.isEmpty(), error.isEmpty() ? tr("Saved %1").arg(QFileInfo(target).fileName()) : error, to);
    });
    watcher->setFuture(QtConcurrent::run(std::move(work)));
}

void SheetController::exportDxf(const QUrl& to)
{
    if (!document_) return;
    edit_.settleTyping();
    run(to, [document = document_, removed = edit_.removedFlags(), notes = edit_.notes(), style = edit_.style(), layers = edit_.layerEdits(), path = to.toLocalFile()]() -> QString {
        const auto bytes = writeDxf(*document, removed, notes, style, layers);
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes.data(), static_cast<qint64>(bytes.size())) != static_cast<qint64>(bytes.size()) || !file.commit())
            return tr("The file could not be written: %1").arg(file.errorString());
        return {};
    });
}

void SheetController::exportPdf(const QUrl& to, const bool allPages, const QString& paper)
{
    if (!current_) return;
    edit_.settleTyping();
    std::vector<std::pair<int, SheetPrint>> wanted;
    for (int page = 0; page < static_cast<int>(document_->pages.size()); ++page) {
        if (!allPages && page != page_) continue;
        const auto it = scenes_.find(page);
        wanted.emplace_back(page, print(page, it == scenes_.end() ? nullptr : it->second));
    }
    run(to, [document = document_, wanted = std::move(wanted), layers = layersDrawn_, paper, unit = millimetres_, path = to.toLocalFile(), title = QFileInfo(path_).completeBaseName()]() -> QString {
        std::vector<SheetPrint> pages;
        for (const auto& [number, print] : wanted) {
            pages.push_back(print);
            if (!pages.back().page) pages.back().page = scenePage(document, number, layers);
        }
        return writePdf(path, pages, paper, unit, title);
    });
}

void SheetController::capturePicture(const QUrl& to, const double x, const double y, const double width, const double height, const double viewPixels, const QString& lines, const QString& format)
{
    if (!current_) return;
    edit_.settleTyping();
    const auto shown = print(page_, current_);
    Box region;
    if (width > 0 && height > 0) {
        region.add(Vec{x, y});
        region.add(Vec{x + width, y + height});
    } else {
        region = contentsOf(shown);
        // Nothing at its edge is cut in half.
        if (region.valid()) region = region.grown(std::max(region.width(), region.height()) * 0.01);
    }
    const auto widths = kCapturePixels / std::clamp(viewPixels, 400.0, 4000.0);
    const auto vector = format != QStringLiteral("png");
    if (vector && region.valid() && !to.isEmpty()) {
        run(to, [shown, region, widths, lines, format, path = to.toLocalFile()]() -> QString {
            const auto bytes = captureVector(shown, region, widths, lines, format);
            if (bytes.isEmpty()) return tr("There is nothing to capture on this page.");
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) return tr("The file could not be written: %1").arg(file.errorString());
            return {};
        });
        return;
    }
    const auto image = capture(shown, region, kCapturePixels, widths, lines);
    if (image.isNull()) {
        emit exported(false, tr("There is nothing to capture on this page."), to);
        return;
    }
    if (to.isEmpty() && vector) {
        // With a picture for the programs that take no lines.
        auto* data = new QMimeData;
        data->setData(format == QStringLiteral("svg") ? QStringLiteral("image/svg+xml") : QStringLiteral("application/pdf"), captureVector(shown, region, widths, lines, format));
        data->setImageData(image);
        QGuiApplication::clipboard()->setMimeData(data);
        emit exported(true, tr("Copied as %1").arg(format.toUpper()), to);
        return;
    }
    if (to.isEmpty()) {
        QGuiApplication::clipboard()->setImage(image);
        emit exported(true, tr("Copied %1 × %2 pixels").arg(image.width()).arg(image.height()), to);
        return;
    }
    run(to, [image, path = to.toLocalFile()]() -> QString {
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || !image.save(&file, "PNG") || !file.commit()) return tr("The file could not be written: %1").arg(file.errorString());
        return {};
    });
}

} // namespace loupe::app::sheet
