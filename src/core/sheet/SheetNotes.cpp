#include "core/sheet/SheetNotes.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>

namespace loupe::sheet {
namespace {

constexpr double kPi = std::numbers::pi;
constexpr double kArrowSlenderness = 0.19; // half its width, for its length

Vec across(Vec v) { return {-v.y, v.x}; }

std::vector<std::string> linesOf(const std::string& text)
{
    std::vector<std::string> lines(1);
    for (const auto c : text) {
        if (c == '\n') lines.emplace_back();
        else if (c != '\r') lines.back() += c;
    }
    return lines;
}

void arrowHead(NoteShape& shape, Vec tip, Vec back, double size)
{
    const auto side = across(back) * (size * kArrowSlenderness);
    shape.fills.push_back({tip, tip + back * size + side, tip + back * size - side});
}

// Words above a line, the way up that reads from the bottom or the right of the page.
void above(NoteShape& shape, const std::string& text, Vec middle, Vec along, double height)
{
    if (along.x < -1e-9 || (std::abs(along.x) <= 1e-9 && along.y < 0)) along = along * -1;
    shape.labels.push_back({text, middle + across(along) * (height * 0.4), along, height, true});
}

void linear(NoteShape& shape, const Note& note, const std::string& text, double width)
{
    const auto h = note.size;
    auto along = note.measure == Note::Measure::Horizontal ? Vec{1, 0} : note.measure == Note::Measure::Vertical ? Vec{0, 1} : unit(note.b - note.a);
    if (along.x == 0 && along.y == 0) along = {1, 0};
    const auto out = across(along);
    const auto from = note.a + out * dot(note.c - note.a, out);
    const auto to = note.b + out * dot(note.c - note.b, out);
    if (dot(to - from, along) < 0) along = along * -1;
    const auto span = length(to - from);
    for (const auto& [point, end] : {std::pair{note.a, from}, std::pair{note.b, to}}) {
        const auto gap = h * 0.3;
        const auto reach = length(end - point);
        if (reach <= gap) continue;
        const auto way = unit(end - point);
        shape.strokes.push_back({point + way * gap, end + way * (h * 0.5)});
    }
    // The number goes where it was put: between the arrows, or beyond one of them.
    const auto fits = span >= width + h * 2.8;
    auto place = dot(note.c - from, along);
    const auto clear = width / 2 + h * 1.8;
    if (fits && place > 0 && place < span) {
        if (std::abs(place - span / 2) < span * 0.15) place = span / 2;
        place = std::clamp(place, width / 2 + h * 1.4, span - width / 2 - h * 1.4);
    } else {
        place = place < span / 2 && place < 0 ? std::min(place, -clear) : std::max(place, span + clear);
    }
    const auto flipped = span < h * 3.2;
    auto start = std::min(0.0, place - width / 2);
    auto end = std::max(span, place + width / 2);
    if (flipped) {
        start = std::min(start, -2.4 * h);
        end = std::max(end, span + 2.4 * h);
    }
    shape.strokes.push_back({from + along * start, from + along * end});
    arrowHead(shape, from, flipped ? along * -1 : along, h * kDimensionArrow);
    arrowHead(shape, to, flipped ? along : along * -1, h * kDimensionArrow);
    above(shape, text, from + along * place, along, h);
}

void radial(NoteShape& shape, const Note& note, const std::string& text, double width)
{
    const auto h = note.size;
    const auto radius = length(note.b - note.a);
    auto way = unit(note.c - note.a);
    if (way.x == 0 && way.y == 0) way = {1, 0};
    auto reach = length(note.c - note.a);
    const auto whole = note.measure == Note::Measure::Diameter;
    const auto rim = note.a + way * radius;
    const auto room = whole ? 2 * radius : radius;
    if (reach < radius && room >= width + h * 2.4) {
        const auto start = whole ? note.a - way * radius : note.a;
        shape.strokes.push_back({start, rim});
        arrowHead(shape, rim, way * -1, h * kDimensionArrow);
        if (whole) arrowHead(shape, start, way, h * kDimensionArrow);
        auto place = reach < radius * 0.25 ? (whole ? 0.0 : radius / 2) : reach;
        const auto least = (whole ? -radius : 0.0) + width / 2 + h * 1.1;
        place = std::clamp(place, least, std::max(least, radius - width / 2 - h * 1.1));
        above(shape, text, note.a + way * place, way, h);
        return;
    }
    reach = std::max(reach, radius + h * 2);
    const auto elbow = note.a + way * reach;
    const auto side = way.x < 0 ? -1.0 : 1.0;
    shape.strokes.push_back({rim, elbow, elbow + Vec{side * (width + h * 0.4), 0}});
    arrowHead(shape, rim, way, h * kDimensionArrow);
    above(shape, text, elbow + Vec{side * (width / 2 + h * 0.2), 0}, {1, 0}, h);
}

// Of the text at `at`, its lines down the page.
void words(NoteShape& shape, const Note& note, Vec baseline)
{
    for (const auto& line : linesOf(note.text)) {
        if (!line.empty()) shape.labels.push_back({line, baseline, {1, 0}, note.size, false});
        baseline.y -= note.size * kNoteLineStep;
    }
}

double segmentDistance(Vec p, Vec a, Vec b)
{
    const auto d = b - a;
    const auto size = dot(d, d);
    const auto t = size > 0 ? std::clamp(dot(p - a, d) / size, 0.0, 1.0) : 0.0;
    return length(p - (a + d * t));
}

} // namespace

bool Note::operator==(const Note& o) const
{
    const auto same = [](Vec p, Vec q) { return p.x == q.x && p.y == q.y; };
    return id == o.id && page == o.page && kind == o.kind && measure == o.measure && same(a, o.a) && same(b, o.b) && same(c, o.c) && scale == o.scale
        && text == o.text && color.kind == o.color.kind && color.rgb == o.color.rgb && weight == o.weight && dashed == o.dashed && size == o.size;
}

double dimensionValue(const Note& note)
{
    const auto d = note.b - note.a;
    double drawn = length(d);
    if (note.measure == Note::Measure::Horizontal) drawn = std::abs(d.x);
    if (note.measure == Note::Measure::Vertical) drawn = std::abs(d.y);
    if (note.measure == Note::Measure::Diameter) drawn *= 2;
    return drawn / (note.scale > 0 ? note.scale : 1);
}

std::string dimensionText(const Note& note, const int decimals)
{
    auto value = dimensionValue(note);
    const auto step = std::pow(10.0, decimals);
    value = std::round(value * step) / step;
    char buffer[64];
    // Not printf's: that writes a comma where the system does.
    auto whole = static_cast<long long>(value);
    auto rest = static_cast<long long>(std::llround((value - static_cast<double>(whole)) * step));
    if (rest >= static_cast<long long>(step)) {
        ++whole;
        rest = 0;
    }
    std::snprintf(buffer, sizeof buffer, "%lld", whole);
    std::string text = buffer;
    if (rest > 0) {
        std::snprintf(buffer, sizeof buffer, "%0*lld", decimals, rest);
        text += '.';
        text += buffer;
        while (text.back() == '0') text.pop_back();
    }
    if (note.measure == Note::Measure::Radius) return "R" + text;
    if (note.measure == Note::Measure::Diameter) return "\xC3\x98" + text;
    return text;
}

std::vector<double> dashesOf(const Note& note) { return {note.size * 1.2, -note.size * 0.8}; }

NoteShape shapeOf(const Note& note, const NoteStyle& style)
{
    NoteShape shape;
    switch (note.kind) {
    case Note::Kind::Line: shape.strokes.push_back({note.a, note.b}); break;
    case Note::Kind::Rectangle: shape.strokes.push_back({note.a, {note.b.x, note.a.y}, note.b, {note.a.x, note.b.y}, note.a}); break;
    case Note::Kind::Circle: {
        const auto out = note.b - note.a;
        std::vector<Vec> rim;
        constexpr int kSteps = 180;
        for (int i = 0; i <= kSteps; ++i) {
            const auto t = 2 * kPi * (i % kSteps) / kSteps;
            rim.push_back(note.a + out * std::cos(t) + across(out) * std::sin(t));
        }
        shape.strokes.push_back(std::move(rim));
        break;
    }
    case Note::Kind::Arrow: {
        const auto way = unit(note.b - note.a);
        const auto head = std::min(note.size * kNoteArrow, length(note.b - note.a));
        shape.strokes.push_back({note.a + way * (head * 0.8), note.b});
        arrowHead(shape, note.a, way, head);
        if (note.text.empty()) break;
        const auto lines = linesOf(note.text);
        double widest = 0;
        for (const auto& line : lines) widest = std::max(widest, style.width(line) * note.size);
        const auto tall = note.size * (1 + kNoteLineStep * static_cast<double>(lines.size() - 1));
        // Beside the tail, or over or under it when the arrow stands upright.
        Vec baseline{note.b.x + (way.x < 0 ? -widest - note.size * 0.5 : note.size * 0.5), note.b.y + tall / 2 - note.size};
        if (std::abs(way.x) < 0.35) baseline = {note.b.x - widest / 2, way.y > 0 ? note.b.y + note.size * 0.5 + tall - note.size : note.b.y - note.size * 1.5};
        words(shape, note, baseline);
        break;
    }
    case Note::Kind::Text: words(shape, note, note.a - Vec{0, note.size}); break;
    case Note::Kind::Dimension: {
        const auto text = dimensionText(note, style.decimals);
        const auto width = style.width(text) * note.size;
        if (note.measure == Note::Measure::Radius || note.measure == Note::Measure::Diameter) radial(shape, note, text, width);
        else linear(shape, note, text, width);
        break;
    }
    }
    for (const auto& list : {&shape.strokes, &shape.fills})
        for (const auto& line : *list)
            for (const auto& p : line) shape.box.add(p);
    for (const auto& label : shape.labels) {
        const auto width = style.width(label.text) * label.height;
        const auto start = label.centred ? label.at - label.along * (width / 2) : label.at;
        for (const auto x : {0.0, width})
            for (const auto y : {-0.25 * label.height, label.height * 1.1}) shape.box.add(start + label.along * x + across(label.along) * y);
    }
    return shape;
}

double distanceTo(const NoteShape& shape, const NoteStyle& style, const Vec at)
{
    auto least = 1e300;
    for (const auto& line : shape.strokes)
        for (std::size_t i = 1; i < line.size(); ++i) least = std::min(least, segmentDistance(at, line[i - 1], line[i]));
    for (const auto& fill : shape.fills)
        for (std::size_t i = 0; i < fill.size(); ++i) least = std::min(least, segmentDistance(at, fill[i], fill[(i + 1) % fill.size()]));
    for (const auto& label : shape.labels) {
        const auto width = style.width(label.text) * label.height;
        const auto d = at - label.at;
        const auto x = dot(d, label.along) + (label.centred ? width / 2 : 0);
        const auto y = dot(d, across(label.along));
        const auto dx = std::max({0.0, -x, x - width});
        const auto dy = std::max({0.0, -0.25 * label.height - y, y - label.height * 1.1});
        least = std::min(least, std::hypot(dx, dy));
    }
    return least;
}

Note moved(Note note, const Vec by)
{
    note.a = note.a + by;
    note.b = note.b + by;
    note.c = note.c + by;
    return note;
}

} // namespace loupe::sheet
