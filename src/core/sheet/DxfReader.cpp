#include "core/sheet/SheetDocument.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <numbers>
#include <map>
#include <unordered_map>
#include <utility>

#ifndef __cpp_lib_to_chars
#include <cstdlib>
#include <locale.h>
#ifdef __APPLE__
#include <xlocale.h>
#endif
#endif

namespace loupe::sheet {
namespace {

constexpr double kPi = std::numbers::pi;
constexpr double kDegree = kPi / 180.0;
constexpr std::size_t kMaximumListLength = 4'000'000;

struct Pair final {
    int code{};
    std::string_view value;
};

double number(std::string_view text)
{
    if (!text.empty() && text.front() == '+') text.remove_prefix(1);
    double value = 0;
#ifdef __cpp_lib_to_chars
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} && std::isfinite(value) ? value : 0.0;
#else
    // Xcode's library reads only whole numbers that way. This one needs an end to the text, and
    // the plain locale: in many others a point is not what comes before decimals.
    static const auto plain = newlocale(LC_ALL_MASK, "C", nullptr);
    std::array<char, 64> copy{};
    text.copy(copy.data(), copy.size() - 1);
    value = strtod_l(copy.data(), nullptr, plain);
    return std::isfinite(value) ? value : 0.0;
#endif
}

int integer(std::string_view text)
{
    if (!text.empty() && text.front() == '+') text.remove_prefix(1);
    int value = 0;
    std::from_chars(text.data(), text.data() + text.size(), value);
    return value;
}

std::uint64_t handleOf(std::string_view text)
{
    std::uint64_t value = 0;
    std::from_chars(text.data(), text.data() + text.size(), value, 16);
    return value;
}

std::string upper(std::string_view text)
{
    std::string result(text);
    for (auto& c : result)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return result;
}

// The file as pairs of lines: a group code, then its value.
class Cursor final {
public:
    explicit Cursor(std::string_view text)
        : text_(text)
    {
        if (text_.starts_with("\xEF\xBB\xBF")) at_ = 3;
    }

    // False at the end of the file, or where what should be a group code is not one.
    bool next(Pair& pair)
    {
        begin_ = at_;
        if (at_ >= text_.size()) return false;
        const auto code = trimmed(line());
        if (code.empty() && at_ >= text_.size()) return false;
        int value = 0;
        const auto result = std::from_chars(code.data(), code.data() + code.size(), value);
        if (result.ec != std::errc{} || result.ptr != code.data() + code.size()) {
            bad_ = true;
            at_ = begin_;
            return false;
        }
        if (at_ >= text_.size()) return false;
        pair.code = value;
        pair.value = line();
        // Only text keeps its leading spaces.
        if (!(value >= 1 && value <= 4) && value != 1000) pair.value = trimmed(pair.value);
        return true;
    }
    [[nodiscard]] std::size_t begin() const { return begin_; } // of the last pair
    [[nodiscard]] std::size_t position() const { return at_; }
    void rewindTo(std::size_t at) { at_ = at; }
    [[nodiscard]] bool bad() const { return bad_; }

private:
    std::string_view line()
    {
        const auto* start = text_.data() + at_;
        const auto left = text_.size() - at_;
        const auto* end = static_cast<const char*>(std::memchr(start, '\n', left));
        const auto size = end ? static_cast<std::size_t>(end - start) : left;
        at_ += end ? size + 1 : size;
        std::string_view result(start, size);
        if (!result.empty() && result.back() == '\r') result.remove_suffix(1);
        return result;
    }
    static std::string_view trimmed(std::string_view text)
    {
        while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
        while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
        return text;
    }

    std::string_view text_;
    std::size_t at_{};
    std::size_t begin_{};
    bool bad_{false};
};

// Where an entity's own coordinates go in the drawing plane, from its extrusion direction
// (the DXF "arbitrary axis algorithm"). Mirrored parts are drawn with (0, 0, -1).
Affine extrusionFrame(double nx, double ny, double nz, double elevation)
{
    const auto size = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (size < 1e-12) return {};
    nx /= size;
    ny /= size;
    nz /= size;
    if (nz > 1 - 1e-12) return {};
    std::array<double, 3> x{};
    if (std::abs(nx) < 1.0 / 64 && std::abs(ny) < 1.0 / 64) x = {nz, 0, -nx}; // Y x N
    else x = {-ny, nx, 0};                                                     // Z x N
    const auto xs = std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
    for (auto& c : x) c /= xs;
    const std::array<double, 3> y{ny * x[2] - nz * x[1], nz * x[0] - nx * x[2], nx * x[1] - ny * x[0]};
    return {{nx * elevation, ny * elevation}, {x[0], x[1]}, {y[0], y[1]}};
}

class Reader final {
public:
    explicit Reader(Document& document)
        : d_(document)
        , cursor_(document.bytes)
    {
        pairs_.reserve(256);
    }

    bool read()
    {
        d_.linetypes.push_back({"CONTINUOUS", {}});
        d_.layers.push_back({"0", {Color::Kind::Foreground, 0}, 0, kByLayer, false, false});
        layerIndex_.emplace("0", 0);
        d_.textStyles.push_back({"STANDARD", {}, 1});
        d_.dimensionStyles.push_back({"STANDARD", 1, 2.5, 1});

        Pair pair;
        bool any = false;
        bool finished = false;
        while (cursor_.next(pair)) {
            if (pair.code != 0) continue;
            if (pair.value == "EOF") {
                finished = true;
                break;
            }
            if (pair.value != "SECTION") continue;
            if (!cursor_.next(pair) || pair.code != 2) break;
            any = true;
            if (pair.value == "HEADER") header();
            else if (pair.value == "TABLES") tables();
            else if (pair.value == "BLOCKS") blocks();
            else if (pair.value == "ENTITIES") entities();
            else if (pair.value == "OBJECTS") objects();
            else skipSection();
        }
        d_.truncated = any && !finished;
        usualLinetypes();
        linkBlocks();
        linkPages();
        return any;
    }

private:
    Document& d_;
    Cursor cursor_;
    std::vector<Pair> pairs_;
    // Entities on sheets, by the sheet's block; those in the ENTITIES section are on the sheet
    // that was open, unless they name their own.
    std::map<std::string, std::vector<Entity>> sheets_;
    struct Layout final {
        std::string name;
        int order{};
        std::uint64_t record{};
        double width{};
        double height{};
    };
    std::vector<Layout> layouts_;
    std::map<std::string, std::uint64_t> sheetEnds_;
    std::unordered_map<std::uint64_t, std::string> recordNames_;
    std::unordered_map<std::uint64_t, std::uint32_t> layerHandles_;
    bool sheetOpen_{false};
    std::unordered_map<std::string, std::uint32_t> layerIndex_;
    std::unordered_map<std::string, std::int32_t> linetypeIndex_{{"CONTINUOUS", 0}};
    std::unordered_map<std::string, std::uint32_t> styleIndex_{{"STANDARD", 0}};
    std::unordered_map<std::string, std::uint32_t> dimensionStyleIndex_{{"STANDARD", 0}};
    std::unordered_map<std::string, std::uint32_t> blockIndex_;
    std::vector<std::string> insertNames_; // as insert index -> block name, linked at the end
    std::string_view lastLayer_;
    std::uint32_t lastLayerIndex_{};
    Affine ocs_;
    bool plainOcs_{true};
    std::string entityType_;

    // The lines every drawing may want, for a file without them: as AutoCAD has them, for inches
    // or for millimetres.
    void usualLinetypes()
    {
        const auto size = d_.measurement == 0 || d_.insUnits == 1 ? 1.0 : 25.4;
        const std::array<Linetype, 3> usual{{{"DASHED", {0.5, -0.25}}, {"HIDDEN", {0.25, -0.125}}, {"CENTER", {1.25, -0.25, 0.25, -0.25}}}};
        for (auto line : usual) {
            if (linetypeIndex_.contains(line.name)) continue;
            for (auto& dash : line.dashes) dash *= size;
            linetypeIndex_.emplace(line.name, static_cast<std::int32_t>(d_.linetypes.size()));
            d_.linetypes.push_back(std::move(line));
        }
    }

    // --- sections -------------------------------------------------------------------------

    void skipSection()
    {
        Pair pair;
        while (cursor_.next(pair))
            if (pair.code == 0 && (pair.value == "ENDSEC" || pair.value == "EOF")) return;
    }

    void header()
    {
        Pair pair;
        std::string_view name;
        while (cursor_.next(pair)) {
            if (pair.code == 0) return;
            if (pair.code == 9) {
                name = pair.value;
                continue;
            }
            if (name == "$ACADVER" && pair.value.size() > 2) d_.version = integer(pair.value.substr(2));
            else if (name == "$DWGCODEPAGE") d_.codepage = pair.value;
            else if (name == "$TILEMODE") sheetOpen_ = integer(pair.value) == 0;
            else if (name == "$INSUNITS") d_.insUnits = integer(pair.value);
            else if (name == "$MEASUREMENT") d_.measurement = integer(pair.value);
            else if (name == "$LTSCALE") d_.linetypeScale = number(pair.value) > 0 ? number(pair.value) : 1;
            else if (name == "$HANDSEED") {
                const auto begin = static_cast<std::uint64_t>(pair.value.data() - d_.bytes.data());
                d_.marks.handSeedBegin = begin;
                d_.marks.handSeedEnd = begin + pair.value.size();
            }
        }
    }

    // Everything up to the next group 0, which is left to be read next.
    void collect()
    {
        pairs_.clear();
        Pair pair;
        while (cursor_.next(pair)) {
            if (pair.code == 0) {
                cursor_.rewindTo(cursor_.begin());
                return;
            }
            if (pairs_.size() < kMaximumListLength) pairs_.push_back(pair);
        }
    }
    [[nodiscard]] std::string_view text(int code, std::string_view fallback = {}) const
    {
        for (const auto& pair : pairs_)
            if (pair.code == code) return pair.value;
        return fallback;
    }
    [[nodiscard]] double real(int code, double fallback = 0) const
    {
        for (const auto& pair : pairs_)
            if (pair.code == code) return number(pair.value);
        return fallback;
    }
    [[nodiscard]] int whole(int code, int fallback = 0) const
    {
        for (const auto& pair : pairs_)
            if (pair.code == code) return integer(pair.value);
        return fallback;
    }
    [[nodiscard]] bool has(int code) const
    {
        return std::any_of(pairs_.begin(), pairs_.end(), [code](const Pair& p) { return p.code == code; });
    }
    [[nodiscard]] Vec vec(int code) const { return {real(code), real(code + 10)}; }

    static Color colorOf(int index)
    {
        index = std::abs(index);
        if (index == 256) return {Color::Kind::ByLayer, 0};
        if (index == 0) return {Color::Kind::ByBlock, 0};
        if (index == 7 || index > 255) return {Color::Kind::Foreground, 0};
        return {Color::Kind::Rgb, indexedColor(index)};
    }

    TableMarks* marksOf(std::string_view table)
    {
        if (table == "LAYER") return &d_.marks.layers;
        if (table == "LTYPE") return &d_.marks.linetypes;
        if (table == "STYLE") return &d_.marks.textStyles;
        if (table == "BLOCK_RECORD") return &d_.marks.blockRecords;
        return nullptr;
    }

    void tables()
    {
        Pair pair;
        std::string_view table;
        while (cursor_.next(pair)) {
            if (pair.code != 0) continue;
            if (pair.value == "ENDSEC" || pair.value == "EOF") return;
            if (pair.value == "TABLE") {
                collect();
                table = text(2);
                if (auto* marks = marksOf(table)) marks->handle = handleOf(text(5));
                noteHandle();
                continue;
            }
            if (pair.value == "ENDTAB") {
                if (auto* marks = marksOf(table)) marks->end = cursor_.begin();
                continue;
            }
            const auto type = pair.value;
            const auto begin = cursor_.begin();
            collect();
            noteHandle();
            if (type == "LAYER") {
                if (d_.marks.layerEnd == 0 || text(2) == "0") {
                    d_.marks.layerBegin = begin;
                    d_.marks.layerEnd = cursor_.position();
                }
                const auto index = layer(text(2));
                layerHandles_[handleOf(text(5))] = index;
                auto& item = d_.layers[index];
                const auto color = whole(62, 7);
                item.color = colorOf(color);
                if (item.color.kind == Color::Kind::ByLayer || item.color.kind == Color::Kind::ByBlock) item.color = {Color::Kind::Foreground, 0};
                if (has(420)) item.color = {Color::Kind::Rgb, static_cast<std::uint32_t>(whole(420)) & 0xFFFFFFu};
                item.off = color < 0;
                item.frozen = (whole(70) & 1) != 0;
                item.linetype = std::max(0, linetype(text(6)));
                item.lineweight = whole(370, kByLayer);
            } else if (type == "LTYPE") {
                const auto index = static_cast<std::size_t>(std::max(0, linetype(text(2))));
                d_.linetypes[index].inFile = true;
                if (index > 0) {
                    d_.linetypes[index].dashes.clear();
                    for (const auto& p : pairs_)
                        if (p.code == 49 && d_.linetypes[index].dashes.size() < 64) d_.linetypes[index].dashes.push_back(number(p.value));
                }
            } else if (type == "STYLE") {
                const auto index = style(text(2));
                d_.textStyles[index].font = text(3);
                d_.textStyles[index].widthFactor = real(41, 1) > 0 ? real(41, 1) : 1;
            } else if (type == "DIMSTYLE") {
                const auto index = dimensionStyle(text(2));
                auto& item = d_.dimensionStyles[index];
                item.lengthFactor = real(144, 1);
                item.arrow = real(41, 2.5);
                item.scale = real(40, 1) > 0 ? real(40, 1) : 1;
                noteHandle(105);
            } else if (type == "BLOCK_RECORD") {
                const auto name = upper(text(2));
                if (name == "*MODEL_SPACE") d_.marks.modelSpaceRecord = handleOf(text(5));
                if (name.starts_with("*PAPER_SPACE")) recordNames_[handleOf(text(5))] = name;
            }
        }
    }

    void noteHandle(int code = 5)
    {
        d_.highestHandle = std::max(d_.highestHandle, handleOf(text(code)));
    }

    void blocks()
    {
        Pair pair;
        Block block;
        bool inside = false;
        while (cursor_.next(pair)) {
            if (pair.code != 0) continue;
            if (pair.value == "ENDSEC" || pair.value == "EOF") {
                d_.marks.blocksEnd = cursor_.begin();
                return;
            }
            if (pair.value == "BLOCK") {
                collect();
                noteHandle();
                block = {};
                block.name = text(2);
                block.base = vec(10);
                block.firstEntity = static_cast<std::uint32_t>(d_.blockEntities.size());
                inside = true;
            } else if (pair.value == "ENDBLK") {
                if (const auto name = upper(block.name); inside && name.starts_with("*PAPER_SPACE")) sheetEnds_[name] = cursor_.begin();
                collect();
                noteHandle();
                if (const auto name = upper(block.name); inside && name.starts_with("*PAPER_SPACE")) {
                    auto& sheet = sheets_[name];
                    sheet.insert(sheet.end(), d_.blockEntities.begin() + block.firstEntity, d_.blockEntities.end());
                    d_.blockEntities.resize(block.firstEntity);
                } else if (inside) {
                    block.entityCount = static_cast<std::uint32_t>(d_.blockEntities.size()) - block.firstEntity;
                    blockIndex_[upper(block.name)] = static_cast<std::uint32_t>(d_.blocks.size());
                    d_.blocks.push_back(block);
                }
                inside = false;
            } else {
                Entity item;
                if (entity(pair.value, cursor_.begin(), item) && inside) d_.blockEntities.push_back(item);
            }
        }
    }

    void entities()
    {
        d_.marks.entitiesBegin = cursor_.position();
        Pair pair;
        while (cursor_.next(pair)) {
            if (pair.code != 0) continue;
            if (pair.value == "ENDSEC" || pair.value == "EOF") {
                d_.marks.entitiesEnd = cursor_.begin();
                return;
            }
            Entity item;
            paperSpace_ = false;
            const auto keep = entity(pair.value, cursor_.begin(), item);
            if (!keep) continue;
            if (!paperSpace_) d_.entities.push_back(item);
            else sheets_[has(410) ? "=" + std::string(text(410)) : "*PAPER_SPACE"].push_back(item);
        }
    }
    bool paperSpace_{false};

    void objects()
    {
        Pair pair;
        while (cursor_.next(pair)) {
            if (pair.code != 0) continue;
            if (pair.value == "ENDSEC" || pair.value == "EOF") return;
            const auto layout = pair.value == "LAYOUT";
            collect();
            noteHandle();
            if (!layout) continue;
            Layout item;
            item.width = real(44);
            item.height = real(45);
            // On its side.
            if (whole(73) % 2 != 0) std::swap(item.width, item.height);
            bool own = false; // past the plot settings, which have a name of their own
            for (const auto& p : pairs_) {
                if (p.code == 100) own = p.value == "AcDbLayout";
                else if (own && p.code == 1) item.name = p.value;
                else if (own && p.code == 71) item.order = integer(p.value);
                else if (own && p.code == 330) item.record = handleOf(p.value);
            }
            layouts_.push_back(std::move(item));
        }
    }

    // The model and every sheet with something on it, as pages, in the order of their tabs.
    void linkPages()
    {
        for (auto& viewport : d_.viewports)
            for (const auto handle : viewport.hiddenLayerHandles)
                if (const auto it = layerHandles_.find(handle); it != layerHandles_.end()) viewport.hiddenLayers.push_back(it->second);
        const auto modelCount = static_cast<std::uint32_t>(d_.entities.size());
        const auto seen = [](const Entity& e) { return !e.invisible && e.primCount > 0; };
        const auto modelSeen = std::any_of(d_.entities.begin(), d_.entities.end(), seen);
        if (modelCount > 0) {
            d_.pages.emplace_back();
            d_.pages.back().model = true;
            d_.pages.back().entityCount = modelCount;
            d_.pages.back().record = d_.marks.modelSpaceRecord;
        }
        std::stable_sort(layouts_.begin(), layouts_.end(), [](const Layout& a, const Layout& b) { return a.order < b.order; });
        const auto addSheet = [&](const std::string& key, std::string name, double width, double height, std::uint64_t record) {
            const auto it = sheets_.find(key);
            if (it == sheets_.end()) return;
            const auto entities = std::move(it->second);
            sheets_.erase(it);
            const auto shows = [&](const Entity& e) { return seen(e) || (e.viewport >= 0 && modelSeen); };
            if (std::none_of(entities.begin(), entities.end(), shows)) return;
            if (key == "*PAPER_SPACE" && sheetOpen_) d_.openPage = d_.pages.size();
            Page page;
            page.name = std::move(name);
            page.firstEntity = static_cast<std::uint32_t>(d_.entities.size());
            page.entityCount = static_cast<std::uint32_t>(entities.size());
            page.paperWidth = width;
            page.paperHeight = height;
            page.record = record;
            if (key.starts_with('=')) page.layout = key.substr(1);
            else if (key != "*PAPER_SPACE") page.insertAt = sheetEnds_[key];
            d_.pages.push_back(std::move(page));
            d_.entities.insert(d_.entities.end(), entities.begin(), entities.end());
        };
        for (const auto& layout : layouts_) {
            addSheet("=" + layout.name, layout.name, layout.width, layout.height, layout.record);
            if (const auto it = recordNames_.find(layout.record); it != recordNames_.end()) addSheet(it->second, layout.name, layout.width, layout.height, layout.record);
        }
        // An old file has one sheet and no name for it; a damaged one may have lost the names.
        while (!sheets_.empty()) {
            const auto key = sheets_.begin()->first;
            const auto before = sheets_.size();
            addSheet(key, key.starts_with('=') ? key.substr(1) : std::string("Layout"), 0, 0, 0);
            if (sheets_.size() == before) break;
        }
        // Nothing to see in the model: a sheet, when there is one.
        if (d_.openPage == 0 && !modelSeen && modelCount > 0 && d_.pages.size() > 1) d_.openPage = 1;
        if (d_.pages.empty()) {
            d_.pages.emplace_back();
            d_.pages.back().model = true;
            d_.pages.back().record = d_.marks.modelSpaceRecord;
        }
        for (auto& page : d_.pages) findScale(page);
    }

    // A part drawn at 4:1 has dimensions that each say a quarter of what is drawn, which is
    // the only place the file says so.
    void findScale(Page& page)
    {
        std::vector<std::pair<double, int>> scales;
        for (auto i = page.firstEntity; i < page.firstEntity + page.entityCount; ++i) {
            const auto dimension = d_.entities[i].dimension;
            if (dimension < 0) continue;
            auto factor = d_.dimensions[static_cast<std::size_t>(dimension)].factor;
            if (!(factor > 1e-6) || factor > 1e6) continue;
            // Drawn in metres with the dimensions in millimetres is another unit, not a scale.
            const auto perUnit = millimetresPerUnit(d_.insUnits);
            if (perUnit > 1)
                for (const auto smaller : {1.0, 10.0, 25.4})
                    if (smaller < perUnit && std::abs(factor - perUnit / smaller) < 1e-3 * factor) factor = 1;
            const auto scale = 1 / factor;
            const auto it = std::find_if(scales.begin(), scales.end(), [&](const auto& s) { return std::abs(s.first - scale) <= 2e-3 * scale; });
            if (it == scales.end()) scales.emplace_back(scale, 1);
            else ++it->second;
        }
        if (scales.empty()) return;
        std::stable_sort(scales.begin(), scales.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        page.scale = scales.front().first;
        page.scaleFromDimensions = true;
        for (std::size_t i = 1; i < scales.size(); ++i) page.otherScales.push_back(scales[i].first);
    }

    bool viewport(Entity& item)
    {
        item.type = "VIEWPORT";
        item.invisible = true;
        // Number 1 is the sheet itself; off, or with no size, there is nothing in it.
        const auto width = real(40);
        const auto height = real(41);
        const auto viewHeight = real(45);
        if (whole(69) == 1 || whole(68, 1) == 0 || (whole(90) & 0x20000) != 0 || width <= 0 || height <= 0 || viewHeight <= 0) return false;
        const auto sideways = std::hypot(real(16), real(26));
        if (sideways > 1e-6 * std::abs(real(36, 1)) || real(36, 1) < 0) {
            ++d_.notShown["3D view on a sheet"];
            return false;
        }
        Viewport view;
        const auto centre = vec(10);
        view.window.add(centre - Vec{width / 2, height / 2});
        view.window.add(centre + Vec{width / 2, height / 2});
        view.scale = height / viewHeight;
        const auto twist = real(51) * kDegree;
        view.place.u = Vec{std::cos(twist), std::sin(twist)} * view.scale;
        view.place.v = Vec{-std::sin(twist), std::cos(twist)} * view.scale;
        view.place.origin = centre - vec(12) * view.scale - view.place.vector(vec(17));
        for (const auto& pair : pairs_)
            if (pair.code == 331 || pair.code == 341) view.hiddenLayerHandles.push_back(handleOf(pair.value));
        item.viewport = static_cast<std::int32_t>(d_.viewports.size());
        d_.viewports.push_back(std::move(view));
        return false;
    }

    // --- names ----------------------------------------------------------------------------

    std::uint32_t layer(std::string_view name)
    {
        if (name == lastLayer_ && !name.empty()) return lastLayerIndex_;
        const auto key = upper(name.empty() ? std::string_view("0") : name);
        const auto [it, added] = layerIndex_.try_emplace(key, static_cast<std::uint32_t>(d_.layers.size()));
        if (added) {
            Layer item;
            item.name = name;
            d_.layers.push_back(std::move(item));
        }
        lastLayer_ = name;
        lastLayerIndex_ = it->second;
        return it->second;
    }
    std::int32_t linetype(std::string_view name)
    {
        if (name.empty()) return kByLayer;
        const auto key = upper(name);
        if (key == "BYLAYER") return kByLayer;
        if (key == "BYBLOCK") return kByBlock;
        const auto [it, added] = linetypeIndex_.try_emplace(key, static_cast<std::int32_t>(d_.linetypes.size()));
        if (added) d_.linetypes.push_back({std::string(name), {}});
        return it->second;
    }
    std::uint32_t style(std::string_view name)
    {
        const auto [it, added] = styleIndex_.try_emplace(upper(name.empty() ? std::string_view("STANDARD") : name),
                                                         static_cast<std::uint32_t>(d_.textStyles.size()));
        if (added) d_.textStyles.push_back({std::string(name), {}, 1});
        return it->second;
    }
    std::uint32_t dimensionStyle(std::string_view name)
    {
        const auto [it, added] = dimensionStyleIndex_.try_emplace(upper(name.empty() ? std::string_view("STANDARD") : name),
                                                                  static_cast<std::uint32_t>(d_.dimensionStyles.size()));
        if (added) d_.dimensionStyles.push_back({std::string(name), 1, 2.5, 1});
        return it->second;
    }

    void linkBlocks()
    {
        for (std::size_t i = 0; i < insertNames_.size(); ++i) {
            const auto it = blockIndex_.find(insertNames_[i]);
            if (it == blockIndex_.end()) {
                d_.inserts[i].block = ~0u;
                ++d_.notShown["missing block"];
                continue;
            }
            auto& insert = d_.inserts[i];
            insert.block = it->second;
            insert.frame.origin = insert.frame.origin - insert.frame.vector(d_.blocks[it->second].base);
        }
    }

    // --- geometry -------------------------------------------------------------------------

    void setFrame(int elevationCode = 30)
    {
        plainOcs_ = true;
        ocs_ = {};
        const auto nz = real(230, 1);
        const auto nx = real(210);
        const auto ny = real(220);
        if (nx == 0 && ny == 0 && nz > 0) return;
        ocs_ = extrusionFrame(nx, ny, nz, real(elevationCode));
        plainOcs_ = false;
    }
    [[nodiscard]] Vec place(Vec p) const { return plainOcs_ ? p : ocs_.point(p); }

    void line(Vec a, Vec b)
    {
        Prim prim;
        prim.a = a;
        prim.b = b;
        d_.prims.push_back(prim);
    }
    void arc(Vec centre, Vec u, Vec v, double t0, double sweep)
    {
        Prim prim;
        prim.kind = Prim::Kind::Arc;
        prim.a = centre;
        prim.u = u;
        prim.v = v;
        prim.t0 = t0;
        prim.sweep = sweep;
        d_.prims.push_back(prim);
    }
    void circularArc(Vec centre, double radius, double from, double to)
    {
        auto sweep = std::fmod(to - from, 2 * kPi);
        if (sweep <= 1e-12) sweep += 2 * kPi;
        arc(place(centre), plainOcs_ ? Vec{radius, 0} : ocs_.vector({radius, 0}), plainOcs_ ? Vec{0, radius} : ocs_.vector({0, radius}), from,
            sweep);
    }
    void bulged(Vec a, Vec b, double bulge)
    {
        const auto chord = b - a;
        const auto size = length(chord);
        if (std::abs(bulge) < 1e-9 || size < 1e-12) {
            line(place(a), place(b));
            return;
        }
        // The centre is square to the chord's middle; a negative bulge turns clockwise.
        const auto middle = (a + b) * 0.5;
        const auto offset = (1 - bulge * bulge) / (4 * bulge);
        const Vec centre{middle.x - chord.y * offset, middle.y + chord.x * offset};
        const auto radius = length(a - centre);
        const auto start = std::atan2(a.y - centre.y, a.x - centre.x);
        arc(place(centre), plainOcs_ ? Vec{radius, 0} : ocs_.vector({radius, 0}), plainOcs_ ? Vec{0, radius} : ocs_.vector({0, radius}), start,
            4 * std::atan(bulge));
    }
    void indexed(Prim::Kind kind, std::size_t index)
    {
        Prim prim;
        prim.kind = kind;
        prim.index = static_cast<std::uint32_t>(index);
        d_.prims.push_back(prim);
    }
    void solid(std::vector<Vec> loop)
    {
        Fill fill;
        fill.loops.push_back(std::move(loop));
        d_.fills.push_back(std::move(fill));
        indexed(Prim::Kind::Fill, d_.fills.size() - 1);
    }
    void arrowHead(Vec tip, Vec from, double size)
    {
        const auto direction = unit(from - tip);
        const Vec side{-direction.y, direction.x};
        solid({tip, tip + direction * size + side * (size / 6), tip + direction * size - side * (size / 6)});
    }

    struct Vertex final {
        Vec at;
        double bulge{};
    };
    void polyline(const std::vector<Vertex>& vertices, bool closed)
    {
        for (std::size_t i = 0; i + 1 < vertices.size(); ++i) bulged(vertices[i].at, vertices[i + 1].at, vertices[i].bulge);
        if (closed && vertices.size() > 1) bulged(vertices.back().at, vertices.front().at, vertices.back().bulge);
    }

    bool entity(std::string_view type, std::size_t begin, Entity& item)
    {
        collect();
        item.begin = begin;
        item.firstPrim = static_cast<std::uint32_t>(d_.prims.size());
        item.handle = handleOf(text(5));
        d_.highestHandle = std::max(d_.highestHandle, item.handle);
        paperSpace_ = whole(67) == 1;
        item.layer = layer(text(8));
        // The common groups, in one pass: most entities have only some of them.
        for (const auto& pair : pairs_) {
            switch (pair.code) {
            case 62: if (item.color.kind != Color::Kind::Rgb || item.color.rgb == 0) item.color = colorOf(integer(pair.value)); break;
            case 420: item.color = {Color::Kind::Rgb, static_cast<std::uint32_t>(integer(pair.value)) & 0xFFFFFFu}; break;
            case 6: item.linetype = linetype(pair.value); break;
            case 48: item.linetypeScale = number(pair.value) > 0 ? number(pair.value) : 1; break;
            case 370: item.lineweight = integer(pair.value); break;
            case 60: item.invisible = integer(pair.value) == 1; break;
            default: break;
            }
        }
        const auto shown = geometry(type, item);
        item.end = cursor_.position();
        item.primCount = static_cast<std::uint32_t>(d_.prims.size()) - item.firstPrim;
        if (!shown) {
            d_.prims.resize(item.firstPrim);
            item.primCount = 0;
            if (!item.invisible && !type.empty()) ++d_.notShown[std::string(type)];
        }
        return true;
    }

    bool geometry(std::string_view type, Entity& item)
    {
        if (type == "LINE") {
            item.type = "LINE";
            line(vec(10), vec(11));
            return true;
        }
        if (type == "LWPOLYLINE") return lightPolyline(item);
        if (type == "ARC" || type == "CIRCLE") {
            setFrame();
            const auto radius = std::abs(real(40));
            const auto circle = type == "CIRCLE";
            item.type = circle ? "CIRCLE" : "ARC";
            item.closed = circle;
            circularArc(vec(10), radius, circle ? 0 : real(50) * kDegree, circle ? 2 * kPi : real(51) * kDegree);
            return true;
        }
        if (type == "TEXT" || type == "ATTRIB") return singleText(item, type == "TEXT" ? "TEXT" : "ATTRIB");
        if (type == "MTEXT") return multiText(item);
        if (type == "INSERT") return insert(item);
        if (type == "POLYLINE") return oldPolyline(item);
        if (type == "ELLIPSE") {
            item.type = "ELLIPSE";
            const auto major = vec(11);
            const auto ratio = real(40, 1);
            const auto turned = real(230, 1) < 0 ? -1.0 : 1.0;
            const Vec minor{-major.y * ratio * turned, major.x * ratio * turned};
            auto from = real(41);
            auto sweep = real(42, 2 * kPi) - from;
            if (sweep <= 1e-12) sweep += 2 * kPi;
            item.closed = sweep >= 2 * kPi - 1e-9;
            arc(vec(10), major, minor, from, std::min(sweep, 2 * kPi));
            return true;
        }
        if (type == "SPLINE") return spline(item);
        if (type == "HATCH") return hatch(item);
        if (type == "DIMENSION") return dimension(item);
        if (type == "SOLID" || type == "TRACE" || type == "3DFACE") {
            item.type = type == "3DFACE" ? "3DFACE" : "SOLID";
            if (type == "3DFACE") {
                plainOcs_ = true;
                const std::array<Vec, 4> p{vec(10), vec(11), vec(12), has(13) ? vec(13) : vec(12)};
                for (std::size_t i = 0; i < 4; ++i) line(p[i], p[(i + 1) % 4]);
                return true;
            }
            setFrame();
            std::vector<Vec> loop{place(vec(10)), place(vec(11))};
            if (has(13)) loop.push_back(place(vec(13)));
            loop.push_back(place(vec(12)));
            solid(std::move(loop));
            return true;
        }
        if (type == "POINT") {
            item.type = "POINT";
            Prim prim;
            prim.kind = Prim::Kind::Point;
            prim.a = vec(10);
            d_.prims.push_back(prim);
            return true;
        }
        if (type == "LEADER") return leader(item);
        if (type == "MULTILEADER" || type == "MLEADER") return multiLeader(item);
        if (type == "ACAD_TABLE") {
            item.type = "TABLE";
            addInsert(text(2), {vec(10), {1, 0}, {0, 1}});
            return true;
        }
        if (type == "VIEWPORT") return viewport(item);
        if (type == "ATTDEF" || type == "SEQEND" || type == "VERTEX") {
            // A template, or a stray end: nothing to look at.
            item.invisible = true;
            return false;
        }
        return false;
    }

    bool lightPolyline(Entity& item)
    {
        item.type = "POLYLINE";
        setFrame(38);
        item.closed = (whole(70) & 1) != 0;
        item.width = std::max(0.0, real(43));
        std::vector<Vertex> vertices;
        vertices.reserve(static_cast<std::size_t>(std::clamp(whole(90), 0, 100'000)));
        double widest = 0;
        for (const auto& pair : pairs_) {
            if (pair.code == 10) vertices.push_back({{number(pair.value), 0}, 0});
            else if (vertices.empty()) continue;
            else if (pair.code == 20) vertices.back().at.y = number(pair.value);
            else if (pair.code == 42) vertices.back().bulge = number(pair.value);
            else if (pair.code == 40 || pair.code == 41) widest = std::max(widest, number(pair.value));
        }
        if (item.width == 0 && widest > 0 && vertices.size() == 2) {
            // Two points with a width each: how arrows are often drawn.
            const auto from = real(40);
            const auto to = real(41);
            const auto a = vertices[0].at;
            const auto b = vertices[1].at;
            const auto along = unit(b - a);
            const Vec side{-along.y, along.x};
            solid({place(a + side * (from / 2)), place(b + side * (to / 2)), place(b - side * (to / 2)), place(a - side * (from / 2))});
            return true;
        }
        polyline(vertices, item.closed);
        return !vertices.empty();
    }

    bool oldPolyline(Entity& item)
    {
        item.type = "POLYLINE";
        setFrame();
        const auto flags = whole(70);
        item.closed = (flags & 1) != 0;
        item.width = std::max(0.0, real(40));
        const auto frame = ocs_;
        const auto plain = plainOcs_ || (flags & 8) != 0;
        const auto paper = paperSpace_;
        const auto mesh = (flags & (16 | 64)) != 0;
        std::vector<Vertex> vertices;
        Pair pair;
        while (cursor_.next(pair)) {
            if (pair.code != 0) continue;
            if (pair.value != "VERTEX" && pair.value != "SEQEND") {
                cursor_.rewindTo(cursor_.begin());
                break;
            }
            const auto end = pair.value == "SEQEND";
            collect();
            noteHandle();
            if (end) break;
            // The control points of a fitted curve are not on it.
            if ((whole(70) & 16) == 0) vertices.push_back({vec(10), real(42)});
        }
        paperSpace_ = paper;
        ocs_ = frame;
        plainOcs_ = plain;
        if (mesh) return false;
        polyline(vertices, item.closed);
        return !vertices.empty();
    }

    bool spline(Entity& item)
    {
        item.type = "SPLINE";
        Spline curve;
        curve.degree = std::clamp(whole(71, 3), 1, 11);
        std::vector<Vec> fit;
        for (const auto& pair : pairs_) {
            switch (pair.code) {
            case 40: curve.knots.push_back(number(pair.value)); break;
            case 41: curve.weights.push_back(number(pair.value)); break;
            case 10: curve.points.push_back({number(pair.value), 0}); break;
            case 20: if (!curve.points.empty()) curve.points.back().y = number(pair.value); break;
            case 11: fit.push_back({number(pair.value), 0}); break;
            case 21: if (!fit.empty()) fit.back().y = number(pair.value); break;
            default: break;
            }
        }
        item.closed = (whole(70) & 1) != 0;
        const auto count = curve.points.size();
        const auto degree = static_cast<std::size_t>(curve.degree);
        if (count > degree && curve.knots.size() == count + degree + 1 && std::is_sorted(curve.knots.begin(), curve.knots.end())) {
            if (curve.weights.size() != count || std::any_of(curve.weights.begin(), curve.weights.end(), [](double w) { return w <= 0; }))
                curve.weights.clear();
            d_.splines.push_back(std::move(curve));
            indexed(Prim::Kind::Spline, d_.splines.size() - 1);
            return true;
        }
        if (fit.size() < 2) return false;
        // Only the points it goes through. As CAD programs draw it: one cubic through all of
        // them, paced by the distance between them, with the file's end directions or free ends.
        // Points that repeat would give a span of no length.
        fit.erase(std::unique(fit.begin(), fit.end(), [](Vec a, Vec b) { return length(b - a) < 1e-12; }), fit.end());
        if (fit.size() < 2) return false;
        const auto last = fit.size() - 1;
        std::vector<double> span(last);
        for (std::size_t i = 0; i < last; ++i) span[i] = length(fit[i + 1] - fit[i]);
        // below * speed[i-1] + middle * speed[i] + above * speed[i+1] = right, solved in one sweep.
        std::vector<double> above(last + 1);
        std::vector<Vec> speed(last + 1);
        const auto row = [&](std::size_t i, double below, double middle, double next, Vec right) {
            const auto pivot = middle - (i > 0 ? below * above[i - 1] : 0);
            above[i] = next / pivot;
            speed[i] = (i > 0 ? right - speed[i - 1] * below : right) * (1 / pivot);
        };
        const auto direction = [&](int code) { return unit({real(code), real(code + 10)}); };
        const auto given = [](Vec v) { return length(v) > 0.5; };
        if (const auto start = direction(12); given(start)) row(0, 0, 1, 0, start);
        else row(0, 0, 2, 1, (fit[1] - fit[0]) * (3 / span[0]));
        for (std::size_t i = 1; i < last; ++i)
            row(i, span[i], 2 * (span[i - 1] + span[i]), span[i - 1],
                (fit[i] - fit[i - 1]) * (3 * span[i] / span[i - 1]) + (fit[i + 1] - fit[i]) * (3 * span[i - 1] / span[i]));
        if (const auto end = direction(13); given(end)) row(last, 0, 1, 0, end);
        else row(last, 1, 2, 0, (fit[last] - fit[last - 1]) * (3 / span[last - 1]));
        for (auto i = last; i-- > 0;) speed[i] = speed[i] - speed[i + 1] * above[i];
        Spline through;
        through.degree = 3;
        through.points.push_back(fit[0]);
        for (std::size_t i = 0; i < last; ++i) {
            through.points.push_back(fit[i] + speed[i] * (span[i] / 3));
            through.points.push_back(fit[i + 1] - speed[i + 1] * (span[i] / 3));
            through.points.push_back(fit[i + 1]);
        }
        through.knots.assign(4, 0);
        for (std::size_t i = 1; i < last; ++i) through.knots.insert(through.knots.end(), 3, static_cast<double>(i));
        through.knots.insert(through.knots.end(), 4, static_cast<double>(last));
        d_.splines.push_back(std::move(through));
        indexed(Prim::Kind::Spline, d_.splines.size() - 1);
        return true;
    }

    std::uint32_t addInsert(std::string_view name, const Affine& frame)
    {
        d_.inserts.push_back({0, frame});
        insertNames_.push_back(upper(name));
        indexed(Prim::Kind::Insert, d_.inserts.size() - 1);
        return static_cast<std::uint32_t>(d_.inserts.size() - 1);
    }

    bool insert(Entity& item)
    {
        item.type = "INSERT";
        setFrame();
        const auto angle = real(50) * kDegree;
        const Vec along{std::cos(angle), std::sin(angle)};
        const Vec up{-along.y, along.x};
        const auto sx = real(41, 1);
        const auto sy = real(42, 1);
        const auto at = vec(10);
        const auto columns = std::clamp(whole(70, 1), 1, 1000);
        const auto rows = std::clamp(whole(71, 1), 1, 1000);
        const auto dx = real(44);
        const auto dy = real(45);
        const auto name = text(2);
        const auto hasAttributes = whole(66) == 1;
        const auto paper = paperSpace_;
        if (columns * rows <= 20'000)
            for (int row = 0; row < rows; ++row)
                for (int column = 0; column < columns; ++column) {
                    Affine frame{at + along * (column * dx) + up * (row * dy), along * sx, up * sy};
                    addInsert(name, plainOcs_ ? frame : frame.then(ocs_));
                }
        if (hasAttributes) {
            // Its attributes: text of its own, kept with it.
            Pair pair;
            while (cursor_.next(pair)) {
                if (pair.code != 0) continue;
                if (pair.value != "ATTRIB" && pair.value != "SEQEND") {
                    cursor_.rewindTo(cursor_.begin());
                    break;
                }
                const auto end = pair.value == "SEQEND";
                collect();
                noteHandle();
                if (end) break;
                Entity ignored;
                if ((whole(70) & 1) == 0) singleText(ignored, "ATTRIB");
            }
            paperSpace_ = paper;
        }
        return true;
    }

    bool singleText(Entity& item, std::string_view type)
    {
        item.type = type;
        setFrame();
        Text t;
        t.raw = text(1);
        if (t.raw.find_first_not_of(' ') == std::string::npos) return true;
        t.height = std::abs(real(40, 1));
        t.style = style(text(7));
        t.widthFactor = real(41, d_.textStyles[t.style].widthFactor);
        if (!(t.widthFactor > 0)) t.widthFactor = 1;
        const auto horizontal = whole(72);
        const auto vertical = whole(type == "ATTRIB" ? 74 : 73);
        auto angle = real(50) * kDegree;
        auto at = vec(10);
        const auto second = vec(11);
        if (horizontal == 3 || horizontal == 5) {
            const auto across = second - at;
            if (length(across) > 1e-9) {
                angle = std::atan2(across.y, across.x);
                t.fitWidth = length(across);
            }
        } else if ((horizontal != 0 || vertical != 0) && has(11)) {
            at = second;
            t.horizontal = static_cast<std::int8_t>(horizontal == 4 ? 1 : std::clamp(horizontal, 0, 2));
            t.vertical = static_cast<std::int8_t>(horizontal == 4 ? 2 : std::clamp(vertical, 0, 3));
        }
        const Vec along{std::cos(angle), std::sin(angle)};
        Affine frame{at, along, {-along.y, along.x}};
        const auto flags = whole(71);
        if (flags & 2) frame.u = frame.u * -1;
        if (flags & 4) frame.v = frame.v * -1;
        t.frame = plainOcs_ ? frame : frame.then(ocs_);
        d_.texts.push_back(std::move(t));
        indexed(Prim::Kind::Text, d_.texts.size() - 1);
        return true;
    }

    bool multiText(Entity& item)
    {
        item.type = "MTEXT";
        Text t;
        t.multiline = true;
        for (const auto& pair : pairs_)
            if (pair.code == 3) t.raw += pair.value;
        t.raw += text(1);
        t.height = std::abs(real(40, 1));
        t.wrapWidth = std::max(0.0, real(41));
        t.lineSpacing = real(44, 1) > 0 ? real(44, 1) : 1;
        t.style = style(text(7));
        t.widthFactor = d_.textStyles[t.style].widthFactor;
        const auto attachment = std::clamp(whole(71, 1), 1, 9) - 1;
        t.horizontal = static_cast<std::int8_t>(attachment % 3);
        t.vertical = static_cast<std::int8_t>(3 - attachment / 3);
        Vec along{1, 0};
        if (has(11)) along = unit(vec(11));
        else if (has(50)) along = {std::cos(real(50) * kDegree), std::sin(real(50) * kDegree)};
        if (length(along) < 0.5) along = {1, 0};
        const auto side = real(230, 1) < 0 ? -1.0 : 1.0;
        t.frame = {vec(10), along, {-along.y * side, along.x * side}};
        d_.texts.push_back(std::move(t));
        indexed(Prim::Kind::Text, d_.texts.size() - 1);
        return true;
    }

    bool dimension(Entity& item)
    {
        item.type = "DIMENSION";
        DimensionInfo info;
        info.measured = real(42, -1);
        info.text = text(1);
        const auto kind = whole(70) & 7;
        info.angular = kind == 2 || kind == 5;
        info.style = dimensionStyle(text(3));
        if (!info.angular) {
            // Its own setting first, then its style's, unless the size it states says otherwise.
            info.factor = std::abs(d_.dimensionStyles[info.style].lengthFactor);
            for (std::size_t i = 0; i + 1 < pairs_.size(); ++i)
                if (pairs_[i].code == 1070 && integer(pairs_[i].value) == 144 && pairs_[i + 1].code == 1040) info.factor = std::abs(number(pairs_[i + 1].value));
            double drawn = 0;
            if (kind == 0) drawn = std::abs(dot(vec(14) - vec(13), {std::cos(real(50) * kDegree), std::sin(real(50) * kDegree)}));
            else if (kind == 1) drawn = length(vec(14) - vec(13));
            else if (kind == 3) drawn = length(vec(15) - vec(10));
            else if (kind == 4) drawn = length(vec(15) - vec(10));
            else info.factor = 0;
            if (drawn > 1e-9 && info.measured > 1e-9 && info.factor > 0) {
                const auto stated = info.measured / drawn;
                // Some programs state the drawn length, some what the text says.
                if (std::abs(stated - info.factor) > 5e-3 * info.factor && std::abs(stated - 1) > 5e-3) info.factor = stated;
            }
        }
        item.dimension = static_cast<std::int32_t>(d_.dimensions.size());
        d_.dimensions.push_back(std::move(info));
        // Its picture is a block of its own, already in place.
        const auto name = text(2);
        if (name.empty()) return false;
        addInsert(name, {});
        return true;
    }

    bool leader(Entity& item)
    {
        item.type = "LEADER";
        std::vector<Vec> points;
        for (const auto& pair : pairs_) {
            if (pair.code == 10) points.push_back({number(pair.value), 0});
            else if (pair.code == 20 && !points.empty()) points.back().y = number(pair.value);
        }
        if (points.size() < 2) return false;
        for (std::size_t i = 0; i + 1 < points.size(); ++i) line(points[i], points[i + 1]);
        const auto& look = d_.dimensionStyles[dimensionStyle(text(3))];
        if (whole(71, 1) == 1) arrowHead(points[0], points[1], look.arrow * look.scale);
        return true;
    }

    bool multiLeader(Entity& item)
    {
        item.type = "LEADER";
        // Nested braces: CONTEXT_DATA{ ... LEADER{ ... LEADER_LINE{ 10/20 ... } } }.
        Text t;
        bool hasText = false;
        int depth = 0;
        int lineDepth = -1;
        std::vector<Vec> points;
        Vec landing;
        double arrow = 2.5;
        const auto finish = [&] {
            if (points.empty()) return;
            points.push_back(landing);
            for (std::size_t i = 0; i + 1 < points.size(); ++i) line(points[i], points[i + 1]);
            arrowHead(points[0], points[1], arrow);
            points.clear();
        };
        bool any = false;
        for (std::size_t i = 0; i < pairs_.size(); ++i) {
            const auto& pair = pairs_[i];
            if (pair.code >= 300 && pair.code <= 305 && pair.value.ends_with("{")) {
                ++depth;
                if (pair.value == "LEADER_LINE{") lineDepth = depth;
                continue;
            }
            if (pair.code >= 300 && pair.code <= 305 && pair.value == "}") {
                if (depth == lineDepth) {
                    any = true;
                    lineDepth = -1;
                    finish();
                }
                --depth;
                continue;
            }
            if (lineDepth > 0) {
                if (pair.code == 10) points.push_back({number(pair.value), 0});
                else if (pair.code == 20 && !points.empty()) points.back().y = number(pair.value);
            } else if (depth == 2) {
                if (pair.code == 10) landing.x = number(pair.value);
                else if (pair.code == 20) landing.y = number(pair.value);
            } else if (depth == 1) {
                switch (pair.code) {
                case 304: t.raw = pair.value; hasText = true; break;
                case 41: t.height = std::abs(number(pair.value)); break;
                case 140: arrow = number(pair.value); break;
                case 12: t.frame.origin.x = number(pair.value); break;
                case 22: t.frame.origin.y = number(pair.value); break;
                case 43: t.wrapWidth = std::max(0.0, number(pair.value)); break;
                case 42: {
                    const auto angle = number(pair.value);
                    t.frame.u = {std::cos(angle), std::sin(angle)};
                    t.frame.v = {-t.frame.u.y, t.frame.u.x};
                    break;
                }
                case 171: t.horizontal = static_cast<std::int8_t>(std::clamp(integer(pair.value), 1, 3) - 1); break;
                default: break;
                }
            }
        }
        if (hasText && !t.raw.empty()) {
            t.multiline = true;
            t.vertical = 3;
            d_.texts.push_back(std::move(t));
            indexed(Prim::Kind::Text, d_.texts.size() - 1);
            any = true;
        }
        return any;
    }

    bool hatch(Entity& item)
    {
        item.type = "HATCH";
        setFrame();
        Fill fill;
        const auto isSolid = whole(70) == 1;
        std::size_t i = 0;
        const auto find = [&](int code) {
            while (i < pairs_.size() && pairs_[i].code != code) ++i;
            return i < pairs_.size();
        };
        const auto take = [&](int code, double fallback = 0) {
            if (i < pairs_.size() && pairs_[i].code == code) return number(pairs_[i++].value);
            return fallback;
        };
        if (!find(91)) return false;
        const auto loops = integer(pairs_[i++].value);
        const auto sample = [](std::vector<Vec>& loop, Vec centre, Vec u, Vec v, double from, double sweep) {
            const auto steps = std::max(2, static_cast<int>(std::ceil(std::abs(sweep) / (kPi / 36))));
            for (int step = 0; step <= steps; ++step) {
                const auto t = from + sweep * step / steps;
                loop.push_back(centre + u * std::cos(t) + v * std::sin(t));
            }
        };
        for (int l = 0; l < loops && i < pairs_.size(); ++l) {
            if (!find(92)) break;
            const auto flags = integer(pairs_[i++].value);
            std::vector<Vec> loop;
            if (flags & 2) {
                const auto hasBulge = take(72) != 0;
                take(73);
                const auto count = static_cast<std::size_t>(std::clamp(take(93), 0.0, 1e7));
                std::vector<Vertex> vertices;
                for (std::size_t n = 0; n < count && i < pairs_.size() && pairs_[i].code == 10; ++n) {
                    Vertex vertex;
                    vertex.at.x = take(10);
                    vertex.at.y = take(20);
                    if (hasBulge) vertex.bulge = take(42);
                    vertices.push_back(vertex);
                }
                for (std::size_t n = 0; n < vertices.size(); ++n) {
                    const auto a = vertices[n];
                    const auto b = vertices[(n + 1) % vertices.size()].at;
                    loop.push_back(a.at);
                    if (std::abs(a.bulge) < 1e-9 || length(b - a.at) < 1e-12) continue;
                    const auto chord = b - a.at;
                    const auto offset = (1 - a.bulge * a.bulge) / (4 * a.bulge);
                    const auto middle = (a.at + b) * 0.5;
                    const Vec centre{middle.x - chord.y * offset, middle.y + chord.x * offset};
                    const auto radius = length(a.at - centre);
                    sample(loop, centre, {radius, 0}, {0, radius}, std::atan2(a.at.y - centre.y, a.at.x - centre.x), 4 * std::atan(a.bulge));
                }
            } else {
                const auto edges = static_cast<int>(take(93));
                for (int e = 0; e < edges && i < pairs_.size() && pairs_[i].code == 72; ++e) {
                    const auto edge = integer(pairs_[i++].value);
                    if (edge == 1) {
                        Vec a;
                        Vec b;
                        a.x = take(10);
                        a.y = take(20);
                        b.x = take(11);
                        b.y = take(21);
                        loop.push_back(a);
                        loop.push_back(b);
                    } else if (edge == 2 || edge == 3) {
                        Vec centre;
                        centre.x = take(10);
                        centre.y = take(20);
                        Vec u;
                        Vec v;
                        if (edge == 2) {
                            const auto radius = take(40);
                            u = {radius, 0};
                            v = {0, radius};
                        } else {
                            u.x = take(11);
                            u.y = take(21);
                            const auto ratio = take(40, 1);
                            v = {-u.y * ratio, u.x * ratio};
                        }
                        auto from = take(50) * kDegree;
                        auto to = take(51) * kDegree;
                        const auto forward = take(73, 1) != 0;
                        if (!forward) {
                            // Clockwise edges give their angles mirrored.
                            from = -from;
                            to = -to;
                        }
                        auto sweep = to - from;
                        if (forward && sweep <= 0) sweep += 2 * kPi;
                        if (!forward && sweep >= 0) sweep -= 2 * kPi;
                        sample(loop, centre, u, v, from, sweep);
                    } else if (edge == 4) {
                        Spline curve;
                        curve.degree = std::clamp(static_cast<int>(take(94, 3)), 1, 11);
                        const auto rational = take(73) != 0;
                        take(74);
                        const auto knots = static_cast<std::size_t>(std::clamp(take(95), 0.0, 1e6));
                        const auto points = static_cast<std::size_t>(std::clamp(take(96), 0.0, 1e6));
                        while (curve.knots.size() < knots && i < pairs_.size() && pairs_[i].code == 40) curve.knots.push_back(take(40));
                        while (curve.points.size() < points && i < pairs_.size() && pairs_[i].code == 10) {
                            Vec p;
                            p.x = take(10);
                            p.y = take(20);
                            curve.points.push_back(p);
                            if (rational) curve.weights.push_back(take(42, 1));
                        }
                        if (curve.points.size() > static_cast<std::size_t>(curve.degree)
                            && curve.knots.size() == curve.points.size() + static_cast<std::size_t>(curve.degree) + 1) {
                            const auto steps = static_cast<int>(std::min<std::size_t>(curve.points.size() * 8, 4000));
                            for (int step = 0; step <= steps; ++step)
                                loop.push_back(curve.at(curve.first() + (curve.last() - curve.first()) * step / steps));
                        }
                        // Fit data, where a newer file has it, is skipped to the next edge.
                        while (i < pairs_.size() && pairs_[i].code != 72 && pairs_[i].code != 92 && pairs_[i].code != 97 && pairs_[i].code != 75) ++i;
                    } else {
                        break;
                    }
                }
            }
            if (loop.size() > 2) {
                for (auto& p : loop) p = place(p);
                fill.loops.push_back(std::move(loop));
            }
        }
        if (fill.loops.empty()) return false;
        if (!isSolid) {
            // The pattern as lines: angle, base, step to the next line, dashes. In the file
            // already turned and scaled, except in the entity's own frame.
            i = 0;
            if (find(78)) {
                const auto count = std::clamp(integer(pairs_[i++].value), 0, 64);
                for (int n = 0; n < count && i < pairs_.size() && pairs_[i].code == 53; ++n) {
                    PatternLine pattern;
                    pattern.angle = take(53) * kDegree;
                    pattern.base.x = take(43);
                    pattern.base.y = take(44);
                    pattern.offset.x = take(45);
                    pattern.offset.y = take(46);
                    const auto dashes = std::clamp(static_cast<int>(take(79)), 0, 32);
                    for (int k = 0; k < dashes; ++k) pattern.dashes.push_back(take(49));
                    if (!plainOcs_) {
                        const auto along = ocs_.vector({std::cos(pattern.angle), std::sin(pattern.angle)});
                        pattern.angle = std::atan2(along.y, along.x);
                        pattern.base = ocs_.point(pattern.base);
                        pattern.offset = ocs_.vector(pattern.offset);
                    }
                    fill.pattern.push_back(std::move(pattern));
                }
            }
            if (fill.pattern.empty()) {
                // A gradient, or a pattern without its lines: the outline at least.
                for (const auto& loop : fill.loops)
                    for (std::size_t n = 0; n < loop.size(); ++n) line(loop[n], loop[(n + 1) % loop.size()]);
                return true;
            }
        }
        d_.fills.push_back(std::move(fill));
        indexed(Prim::Kind::Fill, d_.fills.size() - 1);
        return true;
    }
};

// A binary DXF as the text one it stands for, so there is one reader and one exporter.
bool textFromBinary(const std::string& bytes, std::string& out)
{
    std::size_t at = 22;
    const auto left = [&] { return bytes.size() - at; };
    // R12 writes group codes in one byte (255 then two), later versions always in two: the
    // first code is 0, followed by "SECTION".
    const auto wide = bytes.size() > 24 && bytes[22] == 0 && bytes[23] == 0;
    const auto read16 = [&](std::size_t from) {
        return static_cast<std::int16_t>(static_cast<unsigned char>(bytes[from]) | (static_cast<unsigned char>(bytes[from + 1]) << 8));
    };
    const auto raw = [&]<typename T>(T& value) {
        if (left() < sizeof(T)) return false;
        std::memcpy(&value, bytes.data() + at, sizeof(T));
        at += sizeof(T);
        return true;
    };
    out.reserve(bytes.size() * 3);
    while (at < bytes.size()) {
        int code = 0;
        if (wide) {
            if (left() < 2) return false;
            code = read16(at);
            at += 2;
        } else {
            code = static_cast<unsigned char>(bytes[at++]);
            if (code == 255) {
                if (left() < 2) return false;
                code = read16(at);
                at += 2;
            }
        }
        out += std::to_string(code);
        out += '\n';
        const auto in = [code](int low, int high) { return code >= low && code <= high; };
        if (in(10, 59) || in(110, 149) || in(210, 239) || in(460, 469) || in(1010, 1059)) {
            double value = 0;
            if (!raw(value)) return false;
            std::array<char, 40> buffer{};
            const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
            out.append(buffer.data(), result.ptr);
        } else if (in(60, 79) || in(170, 179) || in(270, 289) || in(370, 389) || in(400, 409) || in(1060, 1070)) {
            std::int16_t value = 0;
            if (!raw(value)) return false;
            out += std::to_string(value);
        } else if (in(90, 99) || in(420, 429) || in(440, 459) || code == 1071) {
            std::int32_t value = 0;
            if (!raw(value)) return false;
            out += std::to_string(value);
        } else if (in(160, 169)) {
            std::int64_t value = 0;
            if (!raw(value)) return false;
            out += std::to_string(value);
        } else if (in(290, 299)) {
            if (left() < 1) return false;
            out += std::to_string(static_cast<int>(bytes[at++]));
        } else if (in(310, 319) || code == 1004) {
            if (left() < 1) return false;
            const auto size = static_cast<std::size_t>(static_cast<unsigned char>(bytes[at++]));
            if (left() < size) return false;
            constexpr std::string_view hex = "0123456789ABCDEF";
            for (std::size_t n = 0; n < size; ++n) {
                const auto byte = static_cast<unsigned char>(bytes[at + n]);
                out += hex[byte >> 4];
                out += hex[byte & 15];
            }
            at += size;
        } else {
            const auto end = bytes.find('\0', at);
            if (end == std::string::npos) return false;
            const auto value = std::string_view(bytes).substr(at, end - at);
            out += value;
            at = end + 1;
            out += '\n';
            if (code == 0 && value == "EOF") return true;
            continue;
        }
        out += '\n';
    }
    return true;
}

} // namespace

ReadResult readDxf(std::string bytes)
{
    ReadResult result;
    auto& document = result.document;
    if (bytes.empty()) {
        result.error = "The file is empty.";
        return result;
    }
    if (bytes.size() > 6 && bytes.starts_with("AC10") && bytes.find('\n') > 6) {
        result.error = "This is a DWG file with a .dxf name. Save it as DXF to open it.";
        return result;
    }
    if (bytes.starts_with("AutoCAD Binary DXF")) {
        std::string converted;
        const auto whole = textFromBinary(bytes, converted);
        document.bytes = std::move(converted);
        document.wasBinary = true;
        document.truncated = !whole;
    } else {
        document.bytes = std::move(bytes);
    }
    Reader reader(document);
    if (!reader.read()) {
        result.error = "This does not look like a DXF file: it has no drawing sections in it.";
        return result;
    }
    if (document.entities.empty() && document.truncated) {
        result.error = "The file ends before the drawing in it begins. It may not have been copied or downloaded completely.";
        return result;
    }
    result.ok = true;
    return result;
}

} // namespace loupe::sheet
