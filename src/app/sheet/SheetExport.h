#pragma once

#include "app/sheet/SheetController.h"
#include "core/sheet/SheetNotes.h"

#include <QByteArray>
#include <QColor>
#include <QImage>
#include <QString>

#include <functional>
#include <memory>
#include <vector>

// An opened drawing on paper and as a picture: the same lines, words and notes as in the view.
namespace loupe::app::sheet {

inline constexpr int kCapturePixels = 3200; // along the longer side

struct SheetPrint final {
    std::shared_ptr<const PageScene> page;
    loupe::sheet::Shown shown;
    std::vector<loupe::sheet::Note> notes; // this page's
    loupe::sheet::NoteStyle style;
};

using SheetColors = std::function<QColor(const loupe::sheet::Color&)>;

// Lines and arrowheads of notes, as triangles the way buildMesh makes them.
struct NoteMeshOptions final {
    loupe::sheet::Vec origin;
    double lineWidthScale{1};
    bool physicalWidths{false};
    double millimetresToPixels{1};
    std::function<std::uint32_t(const loupe::sheet::Color&)> color;
    bool backdrops{true}; // what is behind words and inside shapes
};
[[nodiscard]] loupe::sheet::Mesh noteMesh(const std::vector<loupe::sheet::Note>& notes, const loupe::sheet::NoteStyle& style, const NoteMeshOptions& options);

// Everything on the page that is shown, and its notes.
[[nodiscard]] loupe::sheet::Box contentsOf(const SheetPrint& print);

// "true" (1:1), "a4", "a3", "letter" or "tabloid", which it is made to fit. An empty string, or
// one sentence on what went wrong.
[[nodiscard]] QString writePdf(const QString& path, const std::vector<SheetPrint>& pages, const QString& paper, double millimetresPerUnit, const QString& title);

// The same as lines that stay sharp at any size: "svg" or "pdf", as long as a page is. Empty
// when there is nothing to draw.
[[nodiscard]] QByteArray captureVector(const SheetPrint& print, const loupe::sheet::Box& region, double lineWidthScale, const QString& lines, const QString& format);

// On nothing at all, for a slide or a document. `lines`: "black", "white" or "color".
[[nodiscard]] QImage capture(const SheetPrint& print, const loupe::sheet::Box& region, int longestSide, double lineWidthScale, const QString& lines);

} // namespace loupe::app::sheet
