#include "app/sheet/SheetExport.h"

#include <QBuffer>
#include <QPageSize>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>
#include <QSaveFile>
#include <QSvgGenerator>

#include <algorithm>
#include <array>
#include <cmath>

namespace loupe::app::sheet {
namespace {

using namespace loupe::sheet;

constexpr int kDotsPerInch = 1200;
constexpr double kDotsPerMillimetre = kDotsPerInch / 25.4;
constexpr double kMargin = 10;         // mm, clear of what a printer cannot reach
constexpr double kLargestPaper = 5080; // mm, past which a PDF page is not allowed

std::uint32_t packed(const QColor& c)
{
    return static_cast<std::uint32_t>(c.alpha()) << 24 | static_cast<std::uint32_t>(c.blue()) << 16 | static_cast<std::uint32_t>(c.green()) << 8 | static_cast<std::uint32_t>(c.red());
}
QColor unpacked(const std::uint32_t c) { return QColor(static_cast<int>(c & 0xFF), static_cast<int>(c >> 8 & 0xFF), static_cast<int>(c >> 16 & 0xFF), static_cast<int>(c >> 24)); }

void paintMesh(QPainter& painter, const Mesh& mesh, const std::function<QPointF(Vec)>& place, const double scale)
{
    const auto at = [&](const Corner& corner) { return place({mesh.origin.x + static_cast<double>(corner.x), mesh.origin.y + static_cast<double>(corner.y)}); };
    // Lines that go on from one another are one line, so their joins are round and the file small.
    QPainterPath path;
    QPointF end;
    std::uint32_t color = 0;
    float width = -1;
    const auto flush = [&] {
        if (path.isEmpty()) return;
        painter.strokePath(path, QPen(unpacked(color), static_cast<double>(width), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        path = {};
    };
    for (std::size_t t = 0; t + 2 < mesh.triangles.size();) {
        const auto& first = mesh.corners[mesh.triangles[t]];
        if (first.alongX == 0 && first.alongY == 0) {
            flush();
            // A hair's line around each triangle closes the seams between them.
            const std::array<QPointF, 3> corners{at(first), at(mesh.corners[mesh.triangles[t + 1]]), at(mesh.corners[mesh.triangles[t + 2]])};
            const auto fill = unpacked(first.rgba);
            painter.setPen(QPen(fill, std::min(1.0, kDotsPerMillimetre * 0.01), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.setBrush(fill);
            painter.drawPolygon(corners.data(), 3);
            t += 3;
            continue;
        }
        // Two triangles to a line, whose corners are its start twice and its end twice.
        const auto from = at(first);
        const auto to = at(mesh.corners[mesh.triangles[t] + 2]);
        const auto wide = std::max(first.pixels, static_cast<float>(static_cast<double>(first.units) * scale));
        if (first.rgba != color || wide != width || path.elementCount() > 5000) {
            flush();
            color = first.rgba;
            width = wide;
        }
        if (path.isEmpty() || QLineF(end, from).length() > 1e-3) path.moveTo(from);
        // A dot is a line to itself, which a path leaves out.
        path.lineTo(from == to ? to + QPointF(1e-2, 0) : to);
        end = to;
        t += 6;
    }
    flush();
}

struct Look final {
    bool physical{false};
    bool fills{true}; // a picture in one colour has none: they would hide what is on them
    double lineWidthScale{1};
    double millimetresToPixels{1};
    double tolerancePixels{0.2};
    bool outlines{false}; // words as shapes, the same without their font
};

void paint(QPainter& painter, const SheetPrint& print, const Box& region, const std::function<QPointF(Vec)>& place, const double scale, const Look& look, const SheetColors& colors)
{
    const auto& scene = print.page->scene;
    MeshOptions options;
    options.region = region;
    options.scale = scale;
    options.color = [&](const Color& color) { return packed(colors(color)); };
    options.minimumTextPixels = 0;
    options.physicalWidths = look.physical;
    options.lineWidthScale = look.lineWidthScale;
    options.millimetresToPixels = look.millimetresToPixels;
    options.tolerancePixels = look.tolerancePixels;
    paintMesh(painter, buildMesh(scene, print.shown, options), place, scale);

    const auto words = [&](const TextPiece& piece, const QColor& color) {
        const auto at = place(piece.placed.origin);
        const auto& u = piece.placed.u;
        const auto& v = piece.placed.v;
        painter.save();
        painter.setTransform(QTransform(u.x * scale, -u.y * scale, v.x * scale, -v.y * scale, at.x(), at.y()), true);
        if (look.outlines) {
            QPainterPath letters;
            letters.addText(0, 0, piece.font, piece.text);
            letters.setFillRule(Qt::WindingFill);
            painter.fillPath(letters, color);
        } else {
            painter.setFont(piece.font);
            painter.setPen(color);
            painter.drawText(QPointF(0, 0), piece.text);
        }
        painter.restore();
    };
    for (const auto& word : print.page->words) {
        const auto& item = scene.items[word.item];
        if (print.shown.has(item) && item.box.intersects(region)) words(word.piece, colors(item.color));
    }
    NoteMeshOptions notes;
    notes.origin = {(region.minX + region.maxX) / 2, (region.minY + region.maxY) / 2};
    notes.physicalWidths = look.physical;
    notes.lineWidthScale = look.lineWidthScale;
    notes.millimetresToPixels = look.millimetresToPixels;
    notes.color = options.color;
    notes.backdrops = false;
    // One after the other: what was added later may cover what was there.
    for (const auto& note : print.notes) {
        const auto shape = shapeOf(note, print.style);
        if (look.fills && shape.backdrop.size() > 2) {
            QPainterPath path(place(shape.backdrop.front()));
            for (const auto& p : shape.backdrop) path.lineTo(place(p));
            path.closeSubpath();
            auto fill = QColor::fromRgb(note.fill.rgb);
            fill.setAlphaF(static_cast<float>(note.fillOpacity));
            painter.fillPath(path, fill);
        }
        paintMesh(painter, noteMesh({note}, print.style, notes), place, scale);
        // In one piece: triangles would show where they meet.
        for (const auto& fill : shape.fills) {
            if (fill.size() < 4) continue;
            QPainterPath path(place(fill.front()));
            for (const auto& p : fill) path.lineTo(place(p));
            path.closeSubpath();
            painter.fillPath(path, colors(note.color));
        }
        const auto ink = look.fills && note.filled ? inkOf(note) : note.color;
        for (const auto& label : shape.labels) words(notePiece(label), look.fills && note.filled && ink.kind == Color::Kind::Rgb ? QColor::fromRgb(ink.rgb) : colors(ink));
    }
}

// Black on white paper, and the file's colours where they can be seen on it.
QColor onPaper(const Color& color)
{
    if (color.kind != Color::Kind::Rgb) return Qt::black;
    auto shown = QColor::fromRgb(color.rgb);
    for (int step = 0; step < 12; ++step) {
        const auto light = 0.2126 * std::pow(shown.redF(), 2.2) + 0.7152 * std::pow(shown.greenF(), 2.2) + 0.0722 * std::pow(shown.blueF(), 2.2);
        if (1.05 / (light + 0.05) >= 2.2) break;
        float h = 0;
        float s = 0;
        float l = 0;
        shown.getHslF(&h, &s, &l);
        shown.setHslF(std::max(h, 0.0F), s, std::max(0.0F, l - 0.06F));
    }
    return shown;
}

// The sheet of paper the drawing was made for, when its border says which.
QSizeF standardPaper(const QSizeF& contents)
{
    for (const auto id : {QPageSize::A4, QPageSize::A3, QPageSize::A2, QPageSize::A1, QPageSize::A0, QPageSize::Letter, QPageSize::Tabloid, QPageSize::AnsiC, QPageSize::AnsiD, QPageSize::AnsiE}) {
        const auto upright = QPageSize::size(id, QPageSize::Millimeter);
        for (const auto& paper : {upright, upright.transposed()}) {
            const auto x = paper.width() - contents.width();
            const auto y = paper.height() - contents.height();
            if (x > -0.5 && x < 45 && y > -0.5 && y < 45) return paper;
        }
    }
    return {};
}

SheetColors colorsFor(const QString& lines)
{
    if (lines == QStringLiteral("color")) return onPaper;
    return [white = lines == QStringLiteral("white")](const Color&) { return QColor(white ? Qt::white : Qt::black); };
}

} // namespace

Mesh noteMesh(const std::vector<Note>& notes, const NoteStyle& style, const NoteMeshOptions& options)
{
    Mesh mesh;
    mesh.origin = options.origin;
    const auto local = [&](const Vec p) { return std::pair{static_cast<float>(p.x - mesh.origin.x), static_cast<float>(p.y - mesh.origin.y)}; };
    const auto segment = [&](const Vec a, const Vec b, const float pixels, const std::uint32_t color) {
        auto along = unit(b - a);
        if (along.x == 0 && along.y == 0) along = {1, 0};
        const auto base = static_cast<std::uint32_t>(mesh.corners.size());
        const auto [ax, ay] = local(a);
        const auto [bx, by] = local(b);
        const auto dx = static_cast<float>(along.x);
        const auto dy = static_cast<float>(along.y);
        mesh.corners.push_back({ax, ay, dx, dy, -1, -1, pixels, 0, color});
        mesh.corners.push_back({ax, ay, dx, dy, 1, -1, pixels, 0, color});
        mesh.corners.push_back({bx, by, dx, dy, 1, 1, pixels, 0, color});
        mesh.corners.push_back({bx, by, dx, dy, -1, 1, pixels, 0, color});
        for (const auto corner : {0u, 1u, 2u, 0u, 2u, 3u}) mesh.triangles.push_back(base + corner);
    };
    std::vector<Vec> pieces;
    for (const auto& note : notes) {
        const auto shape = shapeOf(note, style);
        const auto ink = options.color(note.color);
        const auto pixels = static_cast<float>(options.physicalWidths ? note.weight * options.millimetresToPixels : std::clamp(note.weight / 0.3, 1.0, 3.0) * 1.15 * options.lineWidthScale);
        const auto dashed = note.dashed && note.kind != Note::Kind::Dimension;
        if (options.backdrops && shape.backdrop.size() > 3) {
            const auto fill = 0xFF000000u | (note.fill.rgb & 0xFF) << 16 | (note.fill.rgb & 0xFF00) | (note.fill.rgb >> 16 & 0xFF);
            const auto see = static_cast<std::uint32_t>(std::lround(std::clamp(note.fillOpacity, 0.0, 1.0) * 255));
            const auto base = static_cast<std::uint32_t>(mesh.corners.size());
            for (const auto& p : shape.backdrop) {
                const auto [x, y] = local(p);
                mesh.corners.push_back({x, y, 0, 0, 0, 0, 0, 0, (fill & 0xFFFFFF) | see << 24});
            }
            for (std::uint32_t i = 2; i + 1 < shape.backdrop.size(); ++i)
                for (const auto corner : {0u, i - 1, i}) mesh.triangles.push_back(base + corner);
            // A line in its own colour smooths its edge, unless it has one or shows what is behind.
            if (see == 255 && !note.outlined)
                for (std::size_t i = 1; i < shape.backdrop.size(); ++i) segment(shape.backdrop[i - 1], shape.backdrop[i], 1, fill);
        }
        const auto outline = options.color(note.outline);
        auto strokes = shape.strokes;
        if (!shape.border.empty()) strokes.push_back(shape.border);
        for (std::size_t s = 0; s < strokes.size(); ++s) {
            const auto& stroke = strokes[s];
            const auto color = s < shape.strokes.size() ? ink : outline;
            if (dashed) {
                pieces.clear();
                double phase = 0;
                dash(stroke, dashesOf(note), 1, phase, pieces);
                for (std::size_t i = 0; i + 1 < pieces.size(); i += 2) segment(pieces[i], pieces[i + 1], pixels, color);
            } else {
                for (std::size_t i = 1; i < stroke.size(); ++i) segment(stroke[i - 1], stroke[i], pixels, color);
            }
        }
        for (const auto& mark : shape.marks)
            for (std::size_t i = 1; i < mark.size(); ++i) segment(mark[i - 1], mark[i], pixels, ink);
        for (const auto& fill : shape.fills) {
            if (fill.size() > 3 && !options.backdrops) continue; // painted whole
            const auto base = static_cast<std::uint32_t>(mesh.corners.size());
            for (const auto& p : fill) {
                const auto [x, y] = local(p);
                mesh.corners.push_back({x, y, 0, 0, 0, 0, 0, 0, ink});
            }
            for (std::uint32_t i = 2; i < fill.size(); ++i)
                for (const auto corner : {0u, i - 1, i}) mesh.triangles.push_back(base + corner);
            // A thin line around it smooths its edges on the screen.
            if (options.backdrops)
                for (std::size_t i = 0; i < fill.size(); ++i) segment(fill[i], fill[(i + 1) % fill.size()], 1, ink);
        }
    }
    return mesh;
}

Box contentsOf(const SheetPrint& print)
{
    Box box;
    for (const auto& item : print.page->scene.items) {
        if (!print.shown.has(item) || !item.box.valid()) continue;
        box.add(item.view >= 0 ? item.box.within(print.page->scene.document->viewports[static_cast<std::size_t>(item.view)].window) : item.box);
    }
    for (const auto& note : print.notes) box.add(shapeOf(note, print.style).box);
    return box;
}

QString writePdf(const QString& path, const std::vector<SheetPrint>& pages, const QString& paper, const double millimetresPerUnit, const QString& title)
{
    const auto fixed = paper == QStringLiteral("a4") ? QPageSize::A4 : paper == QStringLiteral("a3") ? QPageSize::A3 : paper == QStringLiteral("letter") ? QPageSize::Letter : QPageSize::Tabloid;
    const auto real = paper == QStringLiteral("true");
    struct Sheet final {
        const SheetPrint* print;
        Box contents;
        QSizeF paper;
        double scale; // mm of paper per drawing unit
    };
    std::vector<Sheet> sheets;
    for (const auto& print : pages) {
        Sheet sheet{&print, contentsOf(print), {}, millimetresPerUnit};
        if (!sheet.contents.valid()) continue;
        const QSizeF size(sheet.contents.width() * millimetresPerUnit, sheet.contents.height() * millimetresPerUnit);
        if (real) {
            const auto& page = print.page->scene.document->pages[print.page->scene.page];
            const QSizeF declared(page.paperWidth, page.paperHeight);
            sheet.paper = standardPaper(size);
            if (sheet.paper.isEmpty() && declared.width() + 1 >= size.width() && declared.height() + 1 >= size.height()) sheet.paper = declared;
            if (sheet.paper.isEmpty()) sheet.paper = size + QSizeF(2 * kMargin, 2 * kMargin);
            if (std::max(sheet.paper.width(), sheet.paper.height()) > kLargestPaper)
                return SheetController::tr("At true size this drawing is %1 m long, more than a PDF page can be. Fit it to a paper size instead.")
                    .arg(std::max(size.width(), size.height()) / 1000, 0, 'f', 1);
        } else {
            sheet.paper = QPageSize::size(fixed, QPageSize::Millimeter);
            if (size.width() > size.height()) sheet.paper.transpose();
            sheet.scale *= std::min((sheet.paper.width() - 2 * kMargin) / std::max(size.width(), 1e-9), (sheet.paper.height() - 2 * kMargin) / std::max(size.height(), 1e-9));
        }
        sheets.push_back(sheet);
    }
    if (sheets.empty()) return SheetController::tr("There is nothing to export on this page.");

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return SheetController::tr("The file could not be written: %1").arg(file.errorString());
    {
        QPdfWriter writer(&file);
        writer.setResolution(kDotsPerInch);
        writer.setTitle(title);
        writer.setCreator(QStringLiteral("Loupe"));
        QPainter painter;
        for (const auto& sheet : sheets) {
            writer.setPageSize(QPageSize(sheet.paper, QPageSize::Millimeter, {}, QPageSize::ExactMatch));
            writer.setPageMargins({});
            if (!painter.isActive()) {
                if (!painter.begin(&writer)) return SheetController::tr("The PDF could not be written.");
            } else {
                writer.newPage();
            }
            const auto scale = sheet.scale * kDotsPerMillimetre;
            const Vec middle{(sheet.contents.minX + sheet.contents.maxX) / 2, (sheet.contents.minY + sheet.contents.maxY) / 2};
            const QPointF centre(sheet.paper.width() / 2 * kDotsPerMillimetre, sheet.paper.height() / 2 * kDotsPerMillimetre);
            const auto place = [&](const Vec p) { return centre + QPointF((p.x - middle.x) * scale, (middle.y - p.y) * scale); };
            // Made smaller, its lines are thinner too, but never so thin that they fade.
            Look look;
            look.physical = true;
            look.millimetresToPixels = kDotsPerMillimetre * std::clamp(sheet.scale / millimetresPerUnit, 0.4, 1.0);
            paint(painter, *sheet.print, sheet.contents.grown(1e-6 * (sheet.contents.width() + sheet.contents.height())), place, scale, look, onPaper);
        }
        painter.end();
    }
    return file.commit() ? QString() : SheetController::tr("The file could not be written: %1").arg(file.errorString());
}

QByteArray captureVector(const SheetPrint& print, const Box& region, const double lineWidthScale, const QString& lines, const QString& format)
{
    const auto longest = std::max(region.width(), region.height());
    if (!region.valid() || !(longest > 0)) return {};
    // As a picture is, at the length of an A4 page.
    constexpr double kAcross = 297 / 25.4;
    const auto scale = kCapturePixels / longest;
    const QSizeF size(std::max(1.0, region.width() * scale), std::max(1.0, region.height() * scale));
    Look look;
    look.lineWidthScale = lineWidthScale;
    look.fills = lines == QStringLiteral("color");
    look.tolerancePixels = 0.02; // it may be looked at much larger
    look.outlines = format == QStringLiteral("svg");
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QPainter painter;
    const auto draw = [&] {
        // What goes on past the edge is cut there.
        painter.setClipRect(QRectF(QPointF(0, 0), size));
        paint(painter, print, region, [&](const Vec p) { return QPointF((p.x - region.minX) * scale, (region.maxY - p.y) * scale); }, scale, look, colorsFor(lines));
        return painter.end();
    };
    if (look.outlines) {
        QSvgGenerator svg;
        svg.setOutputDevice(&buffer);
        svg.setResolution(static_cast<int>(std::lround(kCapturePixels / kAcross)));
        svg.setSize(QSize(static_cast<int>(std::ceil(size.width())), static_cast<int>(std::ceil(size.height()))));
        svg.setViewBox(QRectF(QPointF(0, 0), size));
        svg.setTitle(QStringLiteral("Loupe"));
        if (!painter.begin(&svg) || !draw()) return {};
    } else {
        QPdfWriter pdf(&buffer);
        pdf.setCreator(QStringLiteral("Loupe"));
        pdf.setResolution(kDotsPerInch);
        pdf.setPageSize(QPageSize(size * (kAcross * 72 / kCapturePixels), QPageSize::Point, {}, QPageSize::ExactMatch));
        pdf.setPageMargins({});
        if (!painter.begin(&pdf)) return {};
        const auto dots = kDotsPerInch * kAcross / kCapturePixels;
        painter.scale(dots, dots);
        if (!draw()) return {};
    }
    return bytes;
}

QImage capture(const SheetPrint& print, const Box& region, const int longestSide, const double lineWidthScale, const QString& lines)
{
    const auto longest = std::max(region.width(), region.height());
    if (!region.valid() || !(longest > 0)) return {};
    const auto scale = longestSide / longest;
    QImage image(std::max(1, static_cast<int>(std::ceil(region.width() * scale))), std::max(1, static_cast<int>(std::ceil(region.height() * scale))), QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) return {};
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    Look look;
    look.lineWidthScale = lineWidthScale;
    look.fills = lines == QStringLiteral("color");
    const auto colors = colorsFor(lines);
    paint(painter, print, region, [&](const Vec p) { return QPointF((p.x - region.minX) * scale, (region.maxY - p.y) * scale); }, scale, look, colors);
    return image;
}

} // namespace loupe::app::sheet
