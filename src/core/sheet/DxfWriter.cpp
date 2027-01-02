#include "core/sheet/SheetNotes.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>
#include <set>

// Writing an opened DXF file again. What was read is copied byte by byte, since a file holds
// much that Loupe does not draw and must not lose; what was taken out is skipped, and what was
// added is put in where the format wants it.
namespace loupe::sheet {
namespace {

std::string hex(std::uint64_t value)
{
    char buffer[20];
    const auto end = std::to_chars(buffer, buffer + sizeof buffer, value, 16).ptr;
    std::string text(buffer, end);
    for (auto& c : text)
        if (c >= 'a') c = static_cast<char>(c - 'a' + 'A');
    return text;
}

class Writer final {
public:
    Writer(const Document& document, const NoteStyle& style)
        : d_(document)
        , style_(style)
        , modern_(document.version >= 1012)
        , handles_(modern_ || document.marks.handSeedEnd > document.marks.handSeedBegin)
        , end_(document.bytes.find("\r\n") != std::string::npos && document.bytes.find("\r\n") < 400 ? "\r\n" : "\n")
    {
        std::uint64_t seed = 0;
        const auto& m = d_.marks;
        std::from_chars(d_.bytes.data() + m.handSeedBegin, d_.bytes.data() + m.handSeedEnd, seed, 16);
        next_ = std::max(seed, d_.highestHandle + 1);
        for (const auto& block : d_.blocks) used_.insert(upper(block.name));
    }

    std::string write(const std::vector<char>& removed, const std::vector<Note>& notes)
    {
        for (std::size_t i = 0; i < d_.entities.size() && i < removed.size(); ++i)
            if (removed[i] && d_.entities[i].end > d_.entities[i].begin) edit(d_.entities[i].begin, d_.entities[i].end, {});
        if (!notes.empty()) {
            tables(notes);
            for (std::size_t p = 0; p < d_.pages.size(); ++p) {
                const auto& page = d_.pages[p];
                out_.clear();
                for (const auto& note : notes)
                    if (note.page == p) add(note, page);
                const auto at = page.insertAt > 0 ? page.insertAt : d_.marks.entitiesEnd;
                if (!out_.empty()) edit(at, at, std::move(out_));
            }
            if (!records_.empty() && d_.marks.blockRecords.end > 0) edit(d_.marks.blockRecords.end, d_.marks.blockRecords.end, std::move(records_));
            if (!blocks_.empty()) edit(d_.marks.blocksEnd, d_.marks.blocksEnd, std::move(blocks_));
            if (d_.marks.handSeedEnd > d_.marks.handSeedBegin) edit(d_.marks.handSeedBegin, d_.marks.handSeedEnd, hex(next_));
        }
        // What is put in at a place goes before what is taken out from there.
        std::stable_sort(edits_.begin(), edits_.end(), [](const Edit& a, const Edit& b) { return a.begin != b.begin ? a.begin < b.begin : a.end < b.end; });
        std::string result;
        std::size_t size = d_.bytes.size();
        for (const auto& e : edits_) size += e.text.size();
        result.reserve(size);
        std::uint64_t at = 0;
        for (const auto& e : edits_) {
            if (e.begin < at && e.end <= at) continue;
            if (e.begin > at) result.append(d_.bytes, at, e.begin - at);
            result += e.text;
            at = std::max(at, e.end);
        }
        result.append(d_.bytes, at, std::string::npos);
        return result;
    }

private:
    struct Edit final {
        std::uint64_t begin;
        std::uint64_t end;
        std::string text;
    };

    static std::string upper(std::string text)
    {
        for (auto& c : text)
            if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        return text;
    }
    void edit(std::uint64_t begin, std::uint64_t end, std::string text) { edits_.push_back({begin, end, std::move(text)}); }

    // --- pairs ------------------------------------------------------------------------------

    void put(const int code, const std::string_view value)
    {
        auto number = std::to_string(code);
        if (number.size() < 3) out_.append(3 - number.size(), ' ');
        out_ += number;
        out_ += end_;
        out_ += value;
        out_ += end_;
    }
    void put(const int code, const char* value) { put(code, std::string_view(value)); }
    void put(const int code, const int value) { put(code, std::string_view(std::to_string(value))); }
    void put(const int code, const double value)
    {
        char buffer[40];
        const auto result = std::to_chars(buffer, buffer + sizeof buffer, value == 0 ? 0 : value);
        std::string text(buffer, result.ptr);
        if (text.find_first_of(".e") == std::string::npos) text += ".0";
        put(code, std::string_view(text));
    }
    void put(const int code, const Vec at)
    {
        put(code, at.x);
        put(code + 10, at.y);
        put(code + 20, 0.0);
    }
    void subclass(const char* name)
    {
        if (modern_) put(100, name);
    }
    std::uint64_t handle(const std::uint64_t owner)
    {
        const auto own = next_;
        if (!handles_) return 0;
        ++next_;
        put(5, hex(own));
        if (modern_ && owner > 0) put(330, hex(owner));
        return own;
    }

    // Words as the file's version has them: UTF-8 since 2007, before that each character past
    // ASCII by its number.
    std::string words(const std::string& text, const bool multiline) const
    {
        std::string result;
        for (std::size_t i = 0; i < text.size();) {
            const auto c = static_cast<unsigned char>(text[i]);
            if (c == '\n') {
                result += multiline ? "\\P" : " ";
                ++i;
                continue;
            }
            if (c < 0x80) {
                if (multiline && (c == '\\' || c == '{' || c == '}')) result += '\\';
                if (c >= 0x20) result += static_cast<char>(c);
                ++i;
                continue;
            }
            const auto count = c >= 0xF0 ? 4u : c >= 0xE0 ? 3u : 2u;
            std::uint32_t point = c & (0xFFu >> (count + 1));
            for (std::size_t k = 1; k < count && i + k < text.size(); ++k) point = point << 6 | (static_cast<unsigned char>(text[i + k]) & 0x3Fu);
            if (d_.version >= 1021) {
                result.append(text, i, count);
            } else if (point == 0xD8) {
                result += "%%c";
            } else {
                auto digits = hex(point);
                digits.insert(0, digits.size() < 4 ? 4 - digits.size() : 0, '0');
                result += "\\U+" + digits;
            }
            i += count;
        }
        return result;
    }

    // --- tables -----------------------------------------------------------------------------

    void tables(const std::vector<Note>& notes)
    {
        const auto& m = d_.marks;
        const auto has = [](const auto& list, const std::string_view name) {
            return std::any_of(list.begin(), list.end(), [&](const auto& item) { return upper(item.name) == name; });
        };
        if (m.layers.end > 0 && !has(d_.layers, kNotesLayer)) {
            out_.clear();
            layer();
            edit(m.layers.end, m.layers.end, std::move(out_));
        }
        const auto dashed = std::find_if(notes.begin(), notes.end(), [](const Note& n) { return n.dashed; });
        if (dashed != notes.end() && m.linetypes.end > 0) {
            dashes_ = true;
            if (!has(d_.linetypes, "LOUPE_DASHED")) {
                // R12 has no scale for one line, so there the pattern is the first one's.
                const auto unitLength = modern_ ? 1.0 : dashed->size / d_.linetypeScale;
                out_.clear();
                put(0, "LTYPE");
                handle(m.linetypes.handle);
                subclass("AcDbSymbolTableRecord");
                subclass("AcDbLinetypeTableRecord");
                put(2, "LOUPE_DASHED");
                put(70, 0);
                put(3, "Loupe dashed _ _ _ _");
                put(72, 65);
                put(73, 2);
                put(40, 2.0 * unitLength);
                put(49, 1.2 * unitLength);
                if (modern_) put(74, 0);
                put(49, -0.8 * unitLength);
                if (modern_) put(74, 0);
                edit(m.linetypes.end, m.linetypes.end, std::move(out_));
            }
        }
        if (m.textStyles.end > 0) {
            // Chinese, Japanese and Korean need a font that has them.
            const auto wide = std::any_of(notes.begin(), notes.end(), [](const Note& n) {
                return std::any_of(n.text.begin(), n.text.end(), [](const char c) { return static_cast<unsigned char>(c) >= 0xE3; });
            });
            std::string records;
            for (const auto& note : notes) {
                if (textStyles_.contains(note.font)) continue;
                // One for each font, named after it.
                std::string name(kNotesLayer);
                if (!note.font.family.empty()) name += "_" + plainName(note.font.family);
                if (note.font.bold) name += "_BOLD";
                if (note.font.italic) name += "_ITALIC";
                textStyles_[note.font] = name;
                if (has(d_.textStyles, upper(name))) continue;
                out_.clear();
                put(0, "STYLE");
                handle(m.textStyles.handle);
                subclass("AcDbSymbolTableRecord");
                subclass("AcDbTextStyleTableRecord");
                put(2, std::string_view(name));
                put(70, 0);
                put(40, 0.0);
                put(41, 1.0);
                put(50, 0.0);
                put(71, 0);
                put(42, 2.5);
                put(3, std::string_view(fontFile(note.font, wide)));
                put(4, "");
                if (modern_ && (!note.font.family.empty() || note.font.bold || note.font.italic)) {
                    put(1001, "ACAD");
                    put(1000, std::string_view(note.font.family.empty() ? std::string(wide ? "Microsoft YaHei" : "Arial") : words(note.font.family, false)));
                    put(1071, (note.font.italic ? 0x1000000 : 0) | (note.font.bold ? 0x2000000 : 0) | 34);
                }
                records += out_;
            }
            out_.clear();
            if (!records.empty()) edit(m.textStyles.end, m.textStyles.end, std::move(records));
        }
        out_.clear();
    }

    // A font's name as part of a style's: letters and digits only.
    static std::string plainName(const std::string& family)
    {
        std::string name;
        for (const auto c : upper(family))
            if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) name += c;
        if (name.empty())
            for (const auto c : family) name += hex(static_cast<unsigned char>(c));
        return name;
    }
    // The file Windows has a font in, which is what CAD looks for first.
    static std::string fontFile(const NoteFont& font, const bool wide)
    {
        struct Files final {
            std::string_view name;
            std::array<const char*, 4> files; // plain, bold, italic, both
        };
        static constexpr std::array<Files, 9> kFiles{{
            {"ARIAL", {"arial.ttf", "arialbd.ttf", "ariali.ttf", "arialbi.ttf"}},
            {"CALIBRI", {"calibri.ttf", "calibrib.ttf", "calibrii.ttf", "calibriz.ttf"}},
            {"SEGOEUI", {"segoeui.ttf", "segoeuib.ttf", "segoeuii.ttf", "segoeuiz.ttf"}},
            {"VERDANA", {"verdana.ttf", "verdanab.ttf", "verdanai.ttf", "verdanaz.ttf"}},
            {"TIMESNEWROMAN", {"times.ttf", "timesbd.ttf", "timesi.ttf", "timesbi.ttf"}},
            {"GEORGIA", {"georgia.ttf", "georgiab.ttf", "georgiai.ttf", "georgiaz.ttf"}},
            {"COURIERNEW", {"cour.ttf", "courbd.ttf", "couri.ttf", "courbi.ttf"}},
            {"CONSOLAS", {"consola.ttf", "consolab.ttf", "consolai.ttf", "consolaz.ttf"}},
            {"MICROSOFTYAHEI", {"msyh.ttc", "msyhbd.ttc", "msyh.ttc", "msyhbd.ttc"}},
        }};
        const auto name = plainName(font.family);
        const auto which = (font.bold ? 1u : 0u) + (font.italic ? 2u : 0u);
        for (const auto& known : kFiles)
            if (known.name == name) return known.files[which];
        return kFiles[wide ? 8 : 0].files[which];
    }

    // Like the file's own layer 0, which has the plot style and material that its version asks for.
    void layer()
    {
        const auto record = std::string_view(d_.bytes).substr(d_.marks.layerBegin, d_.marks.layerEnd - d_.marks.layerBegin);
        std::size_t at = 0;
        const auto line = [&] {
            const auto end = record.find('\n', at);
            auto text = record.substr(at, end == std::string_view::npos ? end : end - at);
            at = end == std::string_view::npos ? record.size() : end + 1;
            while (!text.empty() && (text.back() == '\r' || text.back() == ' ')) text.remove_suffix(1);
            return text;
        };
        bool group = false;
        while (at < record.size()) {
            auto code = line();
            while (!code.empty() && code.front() == ' ') code.remove_prefix(1);
            int number = -1;
            std::from_chars(code.data(), code.data() + code.size(), number);
            auto value = line();
            if (number != 1 && number != 2 && number != 3)
                while (!value.empty() && value.front() == ' ') value.remove_prefix(1);
            if (number < 0) break;
            if (number >= 1000) break;
            if (number == 102) {
                group = value.starts_with('{');
                continue;
            }
            if (group || number == 420 || number == 430 || number == 440) continue;
            switch (number) {
            case 5: put(5, hex(next_++)); break;
            case 2: put(2, kNotesLayer); break;
            case 70: put(70, 0); break;
            case 62: put(62, 7); break;
            case 6: put(6, "Continuous"); break;
            case 370: put(370, -3); break;
            case 290: break;
            default: put(number, value);
            }
        }
    }

    // --- notes ------------------------------------------------------------------------------

    static int nearestIndex(const std::uint32_t rgb)
    {
        int best = 7;
        auto least = 1 << 30;
        for (int i = 1; i < 256; ++i) {
            const auto c = indexedColor(i);
            const auto part = [&](const int shift) { return static_cast<int>(c >> shift & 0xFF) - static_cast<int>(rgb >> shift & 0xFF); };
            const auto off = part(16) * part(16) + part(8) * part(8) + part(0) * part(0);
            if (off < least) {
                least = off;
                best = i;
            }
        }
        return best;
    }

    struct Place final {
        std::uint64_t owner{};
        bool sheet{false};
        std::string layout;
        std::optional<Color> color; // other than the note's own
        bool block{false}; // inside a dimension's own block: the colour is the dimension's
    };

    void start(const char* type, const Note& note, const Place& place, const bool dashed)
    {
        put(0, type);
        handle(place.owner);
        subclass("AcDbEntity");
        if (place.sheet) put(67, 1);
        if (modern_ && !place.layout.empty()) put(410, place.layout);
        put(8, kNotesLayer);
        if (dashed && dashes_) {
            put(6, "LOUPE_DASHED");
            if (modern_) put(48, note.size / d_.linetypeScale);
        }
        if (place.block) {
            put(62, 0);
            if (d_.version >= 1015) put(370, -2);
            return;
        }
        if (const auto color = place.color ? *place.color : inkOf(note); color.kind == Color::Kind::Rgb) {
            put(62, nearestIndex(color.rgb));
            if (d_.version >= 1018) put(420, static_cast<int>(color.rgb));
        }
        if (d_.version >= 1015) put(370, static_cast<int>(std::lround(note.weight * 100)));
    }

    void line(const Note& note, const Place& place, const Vec a, const Vec b, const bool dashed)
    {
        start("LINE", note, place, dashed);
        subclass("AcDbLine");
        put(10, a);
        put(11, b);
    }
    void solid(const Note& note, const Place& place, const std::vector<Vec>& corners)
    {
        start("SOLID", note, place, false);
        subclass("AcDbTrace");
        put(10, corners[0]);
        put(11, corners[1]);
        put(12, corners[2]);
        put(13, corners[2]);
    }
    void text(const Note& note, const Place& place, const NoteLabel& label)
    {
        start("TEXT", note, place, false);
        subclass("AcDbText");
        const auto width = style_.width(label.text, label.font) * label.height;
        put(10, label.centred ? label.at - label.along * (width / 2) : label.at);
        put(40, label.height);
        put(1, words(label.text, false));
        if (const auto turn = std::atan2(label.along.y, label.along.x) * 180 / std::numbers::pi; std::abs(turn) > 1e-12) put(50, turn);
        if (const auto style = textStyles_.find(note.font); style != textStyles_.end()) put(7, std::string_view(style->second));
        if (label.centred) {
            put(72, 1);
            put(11, label.at);
        }
        subclass("AcDbText");
    }
    // A line through points, or around a shape.
    void polyline(const Note& note, const Place& place, std::vector<Vec> points, const bool closed, const bool dashed)
    {
        if (closed && points.size() > 1) points.pop_back();
        start(modern_ ? "LWPOLYLINE" : "POLYLINE", note, place, dashed);
        subclass("AcDbPolyline");
        if (modern_) {
            put(90, static_cast<int>(points.size()));
        } else {
            put(66, 1);
            put(10, Vec{});
        }
        put(70, closed ? 1 : 0);
        for (const auto& point : points) {
            if (modern_) {
                put(10, point.x);
                put(20, point.y);
            } else {
                start("VERTEX", note, place, false);
                put(10, point);
            }
        }
        if (!modern_) start("SEQEND", note, place, false);
    }
    // What is behind words or inside a shape.
    void filled(const Note& note, Place place, std::vector<Vec> outline)
    {
        if (outline.size() < 4) return;
        place.color = note.fill;
        if (d_.version < 1014) {
            for (std::size_t i = 2; i + 1 < outline.size(); ++i) solid(note, place, {outline[0], outline[i - 1], outline[i]});
            return;
        }
        outline.pop_back();
        start("HATCH", note, place, false);
        if (d_.version >= 1018 && note.fillOpacity < 1) put(440, 0x02000000 | static_cast<int>(std::lround(std::clamp(note.fillOpacity, 0.0, 1.0) * 255)));
        subclass("AcDbHatch");
        put(10, Vec{});
        put(210, 0.0);
        put(220, 0.0);
        put(230, 1.0);
        put(2, "SOLID");
        put(70, 1);
        put(71, 0);
        put(91, 1);
        put(92, 3);
        put(72, 0);
        put(73, 1);
        put(93, static_cast<int>(outline.size()));
        for (const auto& point : outline) {
            put(10, point.x);
            put(20, point.y);
        }
        put(97, 0);
        put(75, 0);
        put(76, 1);
        put(98, 0);
    }
    // A line with bends, as one thing that CAD can go on editing: its curves are a spline's own.
    void path(const Note& note, const Place& place, const std::vector<PathNode>& nodes)
    {
        const auto curved = std::any_of(nodes.begin(), nodes.end(), [](const PathNode& node) { return node.curved(); });
        if (!curved && nodes.size() == 2) {
            line(note, place, nodes[0].at, nodes[1].at, note.dashed);
            return;
        }
        if (!curved || !modern_) {
            polyline(note, place, flattened(nodes), false, note.dashed);
            return;
        }
        std::vector<Vec> controls{nodes.front().at};
        for (std::size_t i = 1; i < nodes.size(); ++i) {
            const auto& from = nodes[i - 1];
            const auto& to = nodes[i];
            const auto flat = from.out.x == 0 && from.out.y == 0 && to.in.x == 0 && to.in.y == 0;
            controls.push_back(flat ? from.at + (to.at - from.at) * (1.0 / 3) : from.at + from.out);
            controls.push_back(flat ? from.at + (to.at - from.at) * (2.0 / 3) : to.at + to.in);
            controls.push_back(to.at);
        }
        start("SPLINE", note, place, note.dashed);
        subclass("AcDbSpline");
        put(210, 0.0);
        put(220, 0.0);
        put(230, 1.0);
        put(70, 8);
        put(71, 3);
        put(72, static_cast<int>(controls.size()) + 4);
        put(73, static_cast<int>(controls.size()));
        put(74, 0);
        put(42, 1e-7);
        put(43, 1e-7);
        const auto pieces = static_cast<int>(nodes.size()) - 1;
        for (int i = 0; i <= pieces; ++i)
            for (int k = 0; k < (i == 0 || i == pieces ? 4 : 3); ++k) put(40, static_cast<double>(i));
        for (const auto& point : controls) put(10, point);
    }
    void paragraph(const Note& note, const Place& place, const Vec topLeft, const Vec along, const std::string& broken)
    {
        start("MTEXT", note, place, false);
        subclass("AcDbMText");
        put(10, topLeft);
        put(40, note.size);
        put(41, 0.0);
        put(71, note.align == Note::Align::Left ? 1 : note.align == Note::Align::Centre ? 2 : 3);
        put(72, 1);
        auto all = words(broken, true);
        // At most 250 bytes in a piece, never through the middle of a character or a code.
        while (all.size() > 250) {
            std::size_t cut = 240;
            while (cut > 1 && ((static_cast<unsigned char>(all[cut]) & 0xC0) == 0x80 || all[cut - 1] == '\\')) --cut;
            if (const auto code = all.rfind("\\U+", cut); code != std::string::npos && cut - code < 7) cut = code;
            put(3, std::string_view(all).substr(0, cut));
            all.erase(0, cut);
        }
        put(1, all);
        if (const auto style = textStyles_.find(note.font); style != textStyles_.end()) put(7, std::string_view(style->second));
        put(11, along);
        put(73, 2);
        put(44, note.leading);
    }

    void overrides(const Note& note)
    {
        put(1001, "ACAD");
        put(1000, "DSTYLE");
        put(1002, "{");
        const auto real = [&](const int variable, const double value) {
            put(1070, variable);
            put(1040, value);
        };
        const auto whole = [&](const int variable, const int value) {
            put(1070, variable);
            put(1070, value);
        };
        real(40, 1);
        real(41, note.size * (note.kind == Note::Kind::Arrow ? kNoteArrow : kDimensionArrow));
        if (note.kind == Note::Kind::Dimension) {
            real(42, note.size * 0.3);
            real(44, note.size * 0.5);
            real(140, note.size);
            real(147, note.size * 0.4);
            real(144, 1 / note.scale);
            whole(73, 0);
            whole(74, 0);
            whole(77, 1);
            whole(78, 8);
            whole(271, style_.decimals);
            whole(278, '.');
            whole(176, 0);
            whole(177, 0);
            whole(178, 0);
        }
        put(1002, "}");
    }

    [[nodiscard]] const std::string& dimensionStyle() const { return d_.dimensionStyles[d_.dimensionStyles.size() > 1 ? 1 : 0].name; }

    // A dimension is its definition, which a CAD program edits, and a block with its picture.
    void dimension(const Note& note, const Place& place, const NoteShape& shape)
    {
        // A file without what a dimension needs gets its picture.
        if (d_.marks.blocksEnd == 0 || (modern_ && d_.marks.blockRecords.end == 0)) {
            for (const auto& stroke : shape.strokes)
                for (std::size_t i = 1; i < stroke.size(); ++i) line(note, place, stroke[i - 1], stroke[i], false);
            for (const auto& fill : shape.fills) solid(note, place, fill);
            for (const auto& label : shape.labels) text(note, place, label);
            return;
        }
        do ++blockNumber_;
        while (used_.contains("*D" + std::to_string(blockNumber_)));
        const auto name = "*D" + std::to_string(blockNumber_);

        auto entities = std::move(out_);
        out_.clear();
        std::uint64_t record = 0;
        if (modern_) {
            put(0, "BLOCK_RECORD");
            record = handle(d_.marks.blockRecords.handle);
            put(100, "AcDbSymbolTableRecord");
            put(100, "AcDbBlockTableRecord");
            put(2, name);
            if (d_.version >= 1015) put(340, "0");
            if (d_.version >= 1021) {
                put(70, 0);
                put(280, 1);
                put(281, 0);
            }
            records_ += out_;
            out_.clear();
        }
        Place inside;
        inside.owner = record;
        inside.block = true;
        put(0, "BLOCK");
        handle(record);
        subclass("AcDbEntity");
        put(8, "0");
        subclass("AcDbBlockBegin");
        put(2, name);
        put(70, 1);
        put(10, Vec{});
        put(3, name);
        put(1, "");
        for (const auto& stroke : shape.strokes)
            for (std::size_t i = 1; i < stroke.size(); ++i) line(note, inside, stroke[i - 1], stroke[i], false);
        for (const auto& fill : shape.fills) solid(note, inside, fill);
        for (const auto& label : shape.labels) text(note, inside, label);
        put(0, "ENDBLK");
        handle(record);
        subclass("AcDbEntity");
        put(8, "0");
        subclass("AcDbBlockEnd");
        blocks_ += out_;
        out_ = std::move(entities);

        using Measure = Note::Measure;
        const auto& label = shape.labels.front();
        const Vec up{-label.along.y, label.along.x};
        const auto radial = note.measure == Measure::Radius || note.measure == Measure::Diameter;
        const auto type = note.measure == Measure::Radius ? 4 : note.measure == Measure::Diameter ? 3 : note.measure == Measure::Aligned ? 1 : 0;
        auto way = unit(note.c - note.a);
        if (way.x == 0 && way.y == 0) way = {1, 0};
        const auto radius = length(note.b - note.a);
        Vec definition;
        if (note.measure == Measure::Radius) definition = note.a;
        else if (note.measure == Measure::Diameter) definition = note.a - way * radius;
        else {
            const auto along = note.measure == Measure::Horizontal ? Vec{1, 0} : note.measure == Measure::Vertical ? Vec{0, 1} : unit(note.b - note.a);
            const Vec out{-along.y, along.x};
            definition = note.b + out * dot(note.c - note.b, out);
        }
        start("DIMENSION", note, place, false);
        subclass("AcDbDimension");
        if (d_.version >= 1024) put(280, 0);
        put(2, name);
        put(10, definition);
        put(11, label.at + up * (label.height / 2));
        put(70, type | 32 | 128);
        if (d_.version >= 1015) {
            put(71, 5);
            put(42, dimensionValue(note));
        }
        put(1, "");
        put(3, std::string_view(dimensionStyle()));
        if (radial) {
            subclass(note.measure == Measure::Radius ? "AcDbRadialDimension" : "AcDbDiametricDimension");
            put(15, note.a + way * radius);
            put(40, std::max(0.0, length(note.c - note.a) - radius));
        } else {
            subclass("AcDbAlignedDimension");
            put(13, note.a);
            put(14, note.b);
            if (type == 0) {
                put(50, note.measure == Measure::Vertical ? 90.0 : 0.0);
                subclass("AcDbRotatedDimension");
            }
        }
        overrides(note);
    }

    void add(const Note& note, const Page& page)
    {
        Place place;
        place.owner = page.record;
        place.sheet = !page.model;
        place.layout = page.layout;
        const auto shape = shapeOf(note, style_);
        if (!shape.backdrop.empty()) filled(note, place, shape.backdrop);
        if (!shape.border.empty()) {
            auto around = place;
            around.color = note.outline;
            polyline(note, around, shape.border, true, note.dashed);
        }
        // Words on a fill have its contrast; the arrow beside them keeps its own colour.
        auto plain = place;
        plain.color = note.color;
        switch (note.kind) {
        case Note::Kind::Line:
            path(note, place, drawnNodesOf(note));
            ends(note, place, shape);
            break;
        case Note::Kind::Rectangle:
            if (note.outlined) polyline(note, place, shape.strokes.front(), true, note.dashed);
            break;
        case Note::Kind::Circle:
            if (!note.outlined) break;
            start("CIRCLE", note, place, note.dashed);
            subclass("AcDbCircle");
            put(10, note.a);
            put(40, length(note.b - note.a));
            break;
        case Note::Kind::Arrow: {
            const auto nodes = nodesOf(note);
            const auto curved = std::any_of(nodes.begin(), nodes.end(), [](const PathNode& node) { return node.curved(); });
            // A leader has one tip and nothing else.
            if (modern_ && !curved && endsOf(note) == std::pair{Note::End::Arrow, Note::End::None}) {
                start("LEADER", note, plain, note.dashed);
                subclass("AcDbLeader");
                put(3, std::string_view(dimensionStyle()));
                put(71, 1);
                put(72, 0);
                put(73, 3);
                put(74, 0);
                put(75, 0);
                put(40, 0.0);
                put(41, 0.0);
                put(76, static_cast<int>(nodes.size()));
                for (const auto& node : nodes) put(10, node.at);
                overrides(note);
            } else {
                path(note, plain, drawnNodesOf(note));
                ends(note, plain, shape);
            }
            labels(note, place, shape);
            break;
        }
        case Note::Kind::Text: labels(note, place, shape); break;
        case Note::Kind::Dimension: dimension(note, place, shape); break;
        }
    }
    void ends(const Note& note, const Place& place, const NoteShape& shape)
    {
        auto solidNote = note;
        solidNote.fill = note.color;
        solidNote.fillOpacity = 1;
        for (auto outline : shape.fills) {
            if (outline.size() == 3) {
                solid(note, place, outline);
                continue;
            }
            outline.push_back(outline.front());
            filled(solidNote, place, std::move(outline));
        }
        for (const auto& mark : shape.marks) {
            const auto closed = mark.size() > 3;
            if (mark.size() == 2) line(note, place, mark[0], mark[1], false);
            else polyline(note, place, mark, closed, false);
        }
    }
    void labels(const Note& note, const Place& place, const NoteShape& shape)
    {
        if (shape.labels.empty()) return;
        const auto lines = linesOf(note, style_);
        if (modern_ && lines.size() > 1) {
            std::string broken;
            for (std::size_t i = 0; i < lines.size(); ++i) broken += (i > 0 ? "\n" : "") + lines[i];
            // From the top of the first line, even one with nothing in it, at the side they are
            // aligned to.
            std::size_t blank = 0;
            while (blank < lines.size() && lines[blank].empty()) ++blank;
            const auto& first = shape.labels.front();
            const Vec up{-first.along.y, first.along.x};
            const auto side = note.align == Note::Align::Left ? 0.0 : note.align == Note::Align::Centre ? 0.5 : 1.0;
            const auto top = first.at + first.along * (side * style_.width(first.text, first.font) * first.height)
                + up * (note.size * (1 + kNoteLineStep * note.leading * static_cast<double>(blank)));
            paragraph(note, place, top, first.along, broken);
            return;
        }
        for (const auto& label : shape.labels) text(note, place, label);
    }

    const Document& d_;
    const NoteStyle& style_;
    bool modern_;  // R13 and later: object types and owners are written out
    bool handles_;
    std::string_view end_;
    std::uint64_t next_{1};
    std::set<std::string> used_;
    int blockNumber_{0};
    bool dashes_{false};
    std::map<NoteFont, std::string> textStyles_;
    std::string out_;
    std::string blocks_;
    std::string records_;
    std::vector<Edit> edits_;
};

} // namespace

std::string writeDxf(const Document& document, const std::vector<char>& removed, const std::vector<Note>& notes, const NoteStyle& style)
{
    return Writer(document, style).write(removed, notes);
}

} // namespace loupe::sheet
