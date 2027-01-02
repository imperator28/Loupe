#pragma once

#include "core/sheet/SheetNotes.h"
#include "core/sheet/SheetScene.h"

#include <QFont>
#include <QString>

#include <vector>

// The words in an opened drawing: out of the file's encoding and formatting codes, and laid out
// line by line the way the drawing says.
namespace loupe::app::sheet {

// A name or text as written in the file. Since 2007 that is UTF-8; before, the file's code page.
[[nodiscard]] QString fromFile(std::string_view bytes, const std::string& codepage);

// Part of a line in one font and size.
struct TextPiece final {
    QString text;
    QFont font;              // at kPiecePixels
    loupe::sheet::Affine placed;    // from the font's pixels (y down, from the baseline's start) to the drawing
};
inline constexpr int kPiecePixels = 48;

[[nodiscard]] std::vector<TextPiece> layOut(const loupe::sheet::Document& document, const loupe::sheet::Text& text);
// What they cover, turned with the text.
[[nodiscard]] loupe::sheet::Quad quadOf(const loupe::sheet::Text& text, const std::vector<TextPiece>& pieces);
// The same words without any formatting, one line per line.
[[nodiscard]] QString plainText(const loupe::sheet::Document& document, const loupe::sheet::Text& text);

// The words added to a drawing. Font size for each unit of its capitals' height, how wide a line
// is for each, and one line as it is drawn.
[[nodiscard]] double noteEm(const loupe::sheet::NoteFont& font);
[[nodiscard]] double noteWidth(const std::string& text, const loupe::sheet::NoteFont& font);
[[nodiscard]] TextPiece notePiece(const loupe::sheet::NoteLabel& label);

} // namespace loupe::app::sheet
