#include "app/sheet/SheetText.h"

#include <QFileInfo>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QHash>
#include <QRegularExpression>
#include <QStringDecoder>

#include <algorithm>
#include <map>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <iconv.h>
#endif

namespace loupe::app::sheet {
namespace {

using loupe::sheet::Affine;
using loupe::sheet::Document;
using loupe::sheet::Text;
using loupe::sheet::Vec;

// "ANSI_936" or "gb2312" to the number Windows knows it by.
int codepageNumber(const std::string& name)
{
    const auto upper = QString::fromLatin1(name.data(), static_cast<qsizetype>(name.size())).toUpper();
    if (upper == QStringLiteral("GB2312")) return 936;
    if (upper == QStringLiteral("BIG5")) return 950;
    if (upper == QStringLiteral("JOHAB")) return 1361;
    return upper.section(QLatin1Char('_'), -1).toInt();
}

std::optional<QString> decode(const std::string_view bytes, const int codepage)
{
    if (codepage <= 0) return std::nullopt;
#ifdef Q_OS_WIN
    const auto size = MultiByteToWideChar(static_cast<UINT>(codepage), 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    if (size <= 0) return std::nullopt;
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(static_cast<UINT>(codepage), 0, bytes.data(), static_cast<int>(bytes.size()), wide.data(), size);
    return QString::fromStdWString(wide);
#else
    const auto converter = iconv_open("UTF-8", ("CP" + std::to_string(codepage)).c_str());
    if (converter == reinterpret_cast<iconv_t>(-1)) return std::nullopt;
    std::string source(bytes);
    std::string result(source.size() * 4 + 16, '\0');
    auto* from = source.data();
    auto* to = result.data();
    auto left = source.size();
    auto room = result.size();
    const auto converted = iconv(converter, &from, &left, &to, &room);
    iconv_close(converter);
    if (converted == static_cast<std::size_t>(-1)) return std::nullopt;
    return QString::fromUtf8(result.data(), static_cast<qsizetype>(result.size() - room));
#endif
}

// \U+4E2D is a character the file's own encoding has no room for; some exporters leave the
// backslash out.
QString withoutEscapes(QString text)
{
    for (qsizetype at = 0; (at = text.indexOf(QStringLiteral("U+"), at, Qt::CaseInsensitive)) >= 0;) {
        bool ok = false;
        const auto code = text.mid(at + 2, 4).size() == 4 ? text.mid(at + 2, 4).toUShort(&ok, 16) : 0;
        if (ok && at > 0 && (text.at(at - 1) == QLatin1Char('\\') || text.at(at - 1) == QLatin1Char('_'))) {
            text.replace(at - 1, 7, QChar(code));
        } else {
            at += 2;
        }
    }
    return text;
}

// The characters of the GD&T symbol font that CAD systems ship, as the symbols they stand for.
QChar symbolOf(const QChar letter)
{
    switch (letter.toLower().unicode()) {
    case 'a': return QChar(0x2220); // angularity
    case 'b': return QChar(0x27C2); // perpendicularity
    case 'c': return QChar(0x23E5); // flatness
    case 'd': return QChar(0x2313); // profile of a surface
    case 'e': return QChar(0x25CB); // circularity
    case 'f': return QChar(0x2225); // parallelism
    case 'g': return QChar(0x232D); // cylindricity
    case 'h': return QChar(0x2197); // circular runout
    case 'i': return QChar(0x232F); // symmetry
    case 'j': return QChar(0x2316); // position
    case 'k': return QChar(0x2312); // profile of a line
    case 'l': return QChar(0x24C1); // least material
    case 'm': return QChar(0x24C2); // maximum material
    case 'n': return QChar(0x2300); // diameter
    case 'o': return QChar(0x25A1); // square
    case 'p': return QChar(0x24C5); // projected zone
    case 'q': return QChar(0x2104); // centre line
    case 'r': return QChar(0x25CE); // concentricity
    case 's': return QChar(0x24C8); // regardless of size
    case 't': return QChar(0x2330); // total runout
    case 'u': return QChar(0x23E4); // straightness
    case 'v': return QChar(0x2334); // counterbore
    case 'w': return QChar(0x2335); // countersink
    case 'x': return QChar(0x21A7); // depth
    case 'y': return QChar(0x2332); // conical taper
    case 'z': return QChar(0x2333); // slope
    default: return letter;
    }
}

struct Style final {
    QFont font;
    bool symbols{false};
    double height{1}; // of the text's
    double width{1};
    double narrowed{1}; // what stands in for a font is set no wider than the font it is for
};
struct Span final {
    enum class Stack : std::uint8_t { None, Top, Bottom };
    QString text;
    Style style;
    Stack stack{Stack::None};
    double fixedWidth{}; // a top, which the bottom after it starts beneath
};
using Line = std::vector<Span>;

double capitalHeight(const QFont& font);

QFont fontNamed(const QString& name, bool* symbols, double* narrowed)
{
    const auto base = QFileInfo(name).completeBaseName().isEmpty() ? name : name.section(QLatin1Char('/'), -1).section(QLatin1Char('\\'), -1).section(QLatin1Char('.'), 0, 0);
    *symbols = base.contains(QStringLiteral("gdt"), Qt::CaseInsensitive);
    QFont font;
    font.setPixelSize(kPiecePixels);
    font.setHintingPreference(QFont::PreferNoHinting);
    font.setKerning(true);
    // A font file's name or the font's own, when this computer has it. A CAD stroke font is
    // never here; the interface font stands in for it.
    static const auto families = QFontDatabase::families();
    static const QHash<QString, QString> files{{QStringLiteral("simsun"), QStringLiteral("SimSun")}, {QStringLiteral("simhei"), QStringLiteral("SimHei")},
                                               {QStringLiteral("msyh"), QStringLiteral("Microsoft YaHei")}, {QStringLiteral("times"), QStringLiteral("Times New Roman")},
                                               {QStringLiteral("cour"), QStringLiteral("Courier New")}, {QStringLiteral("arialn"), QStringLiteral("Arial Narrow")}};
    bool found = false;
    const auto wanted = files.value(base.toLower(), base);
    if (!wanted.isEmpty() && !name.endsWith(QStringLiteral(".shx"), Qt::CaseInsensitive))
        for (const auto& family : families)
            if (family.compare(wanted, Qt::CaseInsensitive) == 0) {
                font.setFamily(family);
                found = true;
            }
    // ISO 3098 letters, the drafting font of most CAD, step 0.72 of their height; those of an
    // interface font near 0.95, which would run a full table cell or title block over its edge.
    *narrowed = 1;
    if (!found && !*symbols && base.startsWith(QStringLiteral("iso"), Qt::CaseInsensitive)) {
        const QString sample = QStringLiteral("ABCDEFGHIKLMNOPRSTUV0123456789");
        const auto step = QFontMetricsF(font).horizontalAdvance(sample) / static_cast<double>(sample.size()) / capitalHeight(font);
        if (step > 0.72) *narrowed = std::max(0.7, 0.72 / step);
    }
    return font;
}

// How much of a font's pixel size its capitals take: a drawing gives a text's height by them.
double capitalHeight(const QFont& font)
{
    const auto height = QFontMetricsF(font).capHeight();
    return height > 1 ? height : kPiecePixels * 0.7;
}
// In units of the text's height.
double widthOf(const Span& span)
{
    return QFontMetricsF(span.style.font).horizontalAdvance(span.text) / capitalHeight(span.style.font) * span.style.height * span.style.width * span.style.narrowed;
}

// %%c, %%d and %%p, in every kind of text.
bool percentCode(const QString& raw, qsizetype& at, QString& out)
{
    if (raw.at(at) != QLatin1Char('%') || at + 2 >= raw.size() || raw.at(at + 1) != QLatin1Char('%')) return false;
    const auto code = raw.at(at + 2).toLower();
    if (code == QLatin1Char('c')) out += QChar(0x2300);
    else if (code == QLatin1Char('d')) out += QChar(0x00B0);
    else if (code == QLatin1Char('p')) out += QChar(0x00B1);
    else if (code == QLatin1Char('%')) out += QLatin1Char('%');
    else if (code.isDigit() && at + 4 < raw.size()) {
        bool ok = false;
        const auto number = raw.mid(at + 2, 3).toUShort(&ok);
        if (!ok) return false;
        out += QChar(number);
        at += 5;
        return true;
    } else if (code != QLatin1Char('u') && code != QLatin1Char('o') && code != QLatin1Char('k')) {
        return false;
    }
    at += 3;
    return true;
}

std::vector<Line> parse(const Document& document, const Text& text)
{
    const auto raw = withoutEscapes(fromFile(text.raw, document.codepage));
    const auto& named = document.textStyles[text.style];
    Style style;
    style.font = fontNamed(fromFile(named.font, document.codepage), &style.symbols, &style.narrowed);
    if (!style.symbols && QString::fromStdString(named.name).compare(QStringLiteral("gdt"), Qt::CaseInsensitive) == 0) style.symbols = true;
    style.width = text.widthFactor > 0 ? text.widthFactor : 1;
    const auto baseWidth = style.width;

    std::vector<Line> lines(1);
    QString run;
    const auto flush = [&] {
        if (run.isEmpty()) return;
        if (style.symbols)
            for (auto& letter : run) letter = symbolOf(letter);
        lines.back().push_back({std::exchange(run, {}), style, Span::Stack::None, 0});
    };
    if (!text.multiline) {
        for (qsizetype at = 0; at < raw.size();)
            if (!percentCode(raw, at, run)) run += raw.at(at++);
        flush();
        return lines;
    }
    std::vector<Style> saved;
    for (qsizetype at = 0; at < raw.size();) {
        if (percentCode(raw, at, run)) continue;
        const auto letter = raw.at(at);
        if (letter == QLatin1Char('{')) {
            flush();
            saved.push_back(style);
            ++at;
            continue;
        }
        if (letter == QLatin1Char('}')) {
            flush();
            if (!saved.empty()) {
                style = saved.back();
                saved.pop_back();
            }
            ++at;
            continue;
        }
        if (letter == QLatin1Char('^') && at + 1 < raw.size()) {
            const auto control = raw.at(at + 1);
            if (control == QLatin1Char('J')) {
                flush();
                lines.emplace_back();
            } else if (control == QLatin1Char('I')) {
                run += QStringLiteral("    ");
            }
            if (control == QLatin1Char('J') || control == QLatin1Char('I') || control == QLatin1Char('M')) {
                at += 2;
                continue;
            }
        }
        if (letter != QLatin1Char('\\') || at + 1 >= raw.size()) {
            if (letter == QLatin1Char('\n')) {
                flush();
                lines.emplace_back();
            } else if (letter != QLatin1Char('\r')) {
                run += letter;
            }
            ++at;
            continue;
        }
        const auto code = raw.at(at + 1);
        at += 2;
        switch (code.unicode()) {
        case 'P':
        case 'N':
        case 'X':
            flush();
            lines.emplace_back();
            continue;
        case '~': run += QChar(0x00A0); continue;
        case '\\':
        case '{':
        case '}': run += code; continue;
        case 'L': case 'l': case 'O': case 'o': case 'K': case 'k': continue;
        default: break;
        }
        // The rest take a value up to a semicolon.
        auto end = raw.indexOf(QLatin1Char(';'), at);
        if (end < 0) end = raw.size();
        const auto value = raw.mid(at, end - at);
        switch (code.unicode()) {
        case 'f':
        case 'F': {
            flush();
            const auto parts = value.split(QLatin1Char('|'));
            style.font = fontNamed(parts.value(0), &style.symbols, &style.narrowed);
            style.font.setBold(parts.contains(QStringLiteral("b1")));
            style.font.setItalic(parts.contains(QStringLiteral("i1")));
            break;
        }
        case 'H':
            flush();
            if (value.endsWith(QLatin1Char('x'))) style.height *= value.chopped(1).toDouble() > 0 ? value.chopped(1).toDouble() : 1;
            else if (value.toDouble() > 0 && text.height > 0) style.height = value.toDouble() / text.height;
            break;
        case 'W':
            flush();
            style.width = baseWidth * (value.chopped(value.endsWith(QLatin1Char('x')) ? 1 : 0).toDouble() > 0 ? value.chopped(value.endsWith(QLatin1Char('x')) ? 1 : 0).toDouble() : 1);
            break;
        case 'S': {
            flush();
            const auto split = value.indexOf(QRegularExpression(QStringLiteral("[\\^/#]")));
            auto top = (split < 0 ? value : value.left(split)).trimmed();
            auto bottom = split < 0 ? QString() : value.mid(split + 1).trimmed();
            const auto codes = [](const QString& part) {
                QString out;
                for (qsizetype p = 0; p < part.size();)
                    if (!percentCode(part, p, out)) out += part.at(p++);
                return out;
            };
            top = codes(top);
            bottom = codes(bottom);
            if (split >= 0 && value.at(split) != QLatin1Char('^')) {
                run = top + QLatin1Char('/') + bottom;
                flush();
                break;
            }
            // One above the other, each at the size it is given: CAD writes that outside.
            Span above{top, style, Span::Stack::Top, 0};
            Span below{bottom, style, Span::Stack::Bottom, 0};
            if (style.symbols)
                for (auto* part : {&above.text, &below.text})
                    for (auto& symbol : *part) symbol = symbolOf(symbol);
            above.fixedWidth = below.fixedWidth = std::max(widthOf(above), widthOf(below));
            lines.back().push_back(above);
            lines.back().push_back(below);
            break;
        }
        default: break; // alignment, colour, slant and spacing
        }
        at = end + 1;
    }
    flush();
    return lines;
}

double widthOf(const Line& line)
{
    double width = 0;
    for (const auto& span : line) width += span.stack == Span::Stack::Top ? 0 : span.stack == Span::Stack::Bottom ? span.fixedWidth : widthOf(span);
    return width;
}

bool breaksAfter(const QString& text, const qsizetype at)
{
    const auto letter = text.at(at);
    return letter.isSpace() || (letter.unicode() >= 0x2E80 && letter.unicode() < 0xFB00);
}

// Breaks lines at the width the text was given. Another font stands in for most of these, so a
// line that is only a little too long is left whole.
std::vector<Line> wrap(std::vector<Line> lines, const double width)
{
    if (width <= 0) return lines;
    std::vector<Line> result;
    for (auto& line : lines) {
        if (widthOf(line) <= width * 1.15) {
            result.push_back(std::move(line));
            continue;
        }
        result.emplace_back();
        double used = 0;
        for (auto& span : line) {
            if (span.stack != Span::Stack::None) {
                result.back().push_back(span);
                if (span.stack == Span::Stack::Bottom) used += span.fixedWidth;
                continue;
            }
            auto rest = span.text;
            while (!rest.isEmpty()) {
                qsizetype word = 0;
                while (word < rest.size() && !breaksAfter(rest, word)) ++word;
                auto part = span;
                part.text = rest.left(std::min(word + 1, rest.size()));
                rest = rest.mid(part.text.size());
                const auto size = widthOf(part);
                if (used > 0 && used + size > width * 1.02) {
                    result.emplace_back();
                    used = 0;
                }
                used += size;
                auto& current = result.back();
                if (!current.empty() && current.back().stack == Span::Stack::None && current.back().style.font == part.style.font
                    && current.back().style.height == part.style.height && current.back().style.width == part.style.width)
                    current.back().text += part.text;
                else current.push_back(std::move(part));
            }
        }
    }
    return result;
}

} // namespace

QString fromFile(const std::string_view bytes, const std::string& codepage)
{
    const auto view = QByteArrayView(bytes.data(), static_cast<qsizetype>(bytes.size()));
    if (std::all_of(bytes.begin(), bytes.end(), [](const char c) { return static_cast<unsigned char>(c) < 0x80; })) return QString::fromLatin1(view);
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString text = utf8(view);
    if (!utf8.hasError()) return text;
    if (const auto known = decode(bytes, codepageNumber(codepage))) return *known;
    return QString::fromLatin1(view);
}

std::vector<TextPiece> layOut(const Document& document, const Text& text)
{
    auto lines = parse(document, text);
    lines = wrap(std::move(lines), text.multiline && text.height > 0 ? text.wrapWidth / text.height : 0);
    constexpr double kLine = 5.0 / 3.0;
    const auto below = static_cast<double>(lines.size() - 1) * kLine * text.lineSpacing;
    // Where the first line's baseline is, in text heights above the insertion point.
    double baseline = 0;
    switch (text.vertical) {
    case 1: baseline = text.multiline ? below : 0.3; break;
    case 2: baseline = text.multiline ? (below - 1) / 2 : -0.5; break;
    case 3: baseline = -1; break;
    default: break;
    }
    std::vector<TextPiece> pieces;
    for (const auto& line : lines) {
        const auto width = widthOf(line);
        const auto stretch = text.fitWidth > 0 && width > 0 ? text.fitWidth / (width * text.height) : 1;
        auto x = text.fitWidth > 0 ? 0 : -width * text.horizontal / 2;
        for (const auto& span : line) {
            const auto scale = text.height * span.style.height / capitalHeight(span.style.font);
            auto y = baseline;
            if (span.stack == Span::Stack::Top) y += 1.25 - span.style.height * 0.5;
            if (span.stack == Span::Stack::Bottom) y += 0.15 - span.style.height * 0.6;
            TextPiece piece;
            piece.text = span.text;
            piece.font = span.style.font;
            piece.placed.origin = text.frame.point({x * stretch * text.height, y * text.height});
            piece.placed.u = text.frame.u * (scale * span.style.width * span.style.narrowed * stretch);
            piece.placed.v = text.frame.v * -scale;
            if (!piece.text.trimmed().isEmpty()) pieces.push_back(std::move(piece));
            if (span.stack != Span::Stack::Top) x += span.stack == Span::Stack::Bottom ? span.fixedWidth : widthOf(span);
        }
        baseline -= kLine * text.lineSpacing;
    }
    return pieces;
}

loupe::sheet::Quad quadOf(const Text& text, const std::vector<TextPiece>& pieces)
{
    const auto& frame = text.frame;
    const auto across = frame.u.x * frame.v.y - frame.u.y * frame.v.x;
    loupe::sheet::Box box; // as the text lies
    if (std::abs(across) > 1e-18)
        for (const auto& piece : pieces) {
            const auto width = QFontMetricsF(piece.font).horizontalAdvance(piece.text);
            const auto capitals = capitalHeight(piece.font);
            // With what reaches over the capitals and below the line.
            for (const auto& corner : {Vec{0, capitals * 0.3}, Vec{width, capitals * 0.3}, Vec{width, capitals * -1.1}, Vec{0, capitals * -1.1}}) {
                const auto d = piece.placed.point(corner) - frame.origin;
                box.add(Vec{(d.x * frame.v.y - d.y * frame.v.x) / across, (frame.u.x * d.y - frame.u.y * d.x) / across});
            }
        }
    if (!box.valid()) return {frame.origin, frame.origin, frame.origin, frame.origin};
    return {frame.point({box.minX, box.minY}), frame.point({box.maxX, box.minY}), frame.point({box.maxX, box.maxY}), frame.point({box.minX, box.maxY})};
}

QString plainText(const Document& document, const Text& text)
{
    QStringList result;
    for (const auto& line : parse(document, text)) {
        QString whole;
        for (const auto& span : line) whole += (span.stack == Span::Stack::Bottom ? QStringLiteral(" / ") : QString()) + span.text;
        result += whole;
    }
    return result.join(QLatin1Char('\n')).trimmed();
}

namespace {
struct Face final {
    QFont font;
    double capitals{};
};
const Face& faceOf(const loupe::sheet::NoteFont& wanted)
{
    // Measured for every word that is drawn or pointed at, on more than one thread.
    thread_local std::map<loupe::sheet::NoteFont, Face> faces;
    const auto [it, isNew] = faces.try_emplace(wanted);
    if (isNew) {
        auto& font = it->second.font;
        if (!wanted.family.empty()) font.setFamily(QString::fromStdString(wanted.family));
        font.setPixelSize(kPiecePixels);
        font.setHintingPreference(QFont::PreferNoHinting);
        font.setBold(wanted.bold);
        font.setItalic(wanted.italic);
        it->second.capitals = capitalHeight(font);
    }
    return it->second;
}
} // namespace

double noteEm(const loupe::sheet::NoteFont& font) { return kPiecePixels / faceOf(font).capitals; }

double noteWidth(const std::string& text, const loupe::sheet::NoteFont& font)
{
    const auto& face = faceOf(font);
    return QFontMetricsF(face.font).horizontalAdvance(QString::fromStdString(text)) / face.capitals;
}

TextPiece notePiece(const loupe::sheet::NoteLabel& label)
{
    const auto& face = faceOf(label.font);
    TextPiece piece;
    piece.text = QString::fromStdString(label.text);
    piece.font = face.font;
    const auto size = label.height / face.capitals;
    piece.placed.origin = label.centred ? label.at - label.along * (noteWidth(label.text, label.font) * label.height / 2) : label.at;
    piece.placed.u = label.along * size;
    piece.placed.v = Vec{label.along.y, -label.along.x} * size;
    return piece;
}

} // namespace loupe::app::sheet
