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

std::vector<std::string> typedLines(const std::string& text)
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
    shape.labels.push_back({text, middle + across(along) * (height * 0.4), along, height, true, {}});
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

// How far the box around words is from them: closer above and below, where lines have air.
Vec paddingOf(const Note& note) { return Vec{0.9, 0.7} * (note.size * note.margin); }

struct Words final {
    std::vector<std::string> lines;
    double width{};
    double height{};
};
Words layOut(const Note& note, const NoteStyle& style)
{
    Words words{linesOf(note, style), note.kind == Note::Kind::Text ? note.wrap : 0, 0};
    if (!(words.width > 0))
        for (const auto& line : words.lines) words.width = std::max(words.width, style.width(line, note.font) * note.size);
    words.height = note.size * (1 + kNoteLineStep * note.leading * static_cast<double>(words.lines.size() - 1));
    return words;
}

// Lines of words in their box, without what is around them.
void write(NoteShape& shape, const Note& note, const NoteStyle& style, const Words& words, const NoteFrame& box)
{
    const auto side = note.align == Note::Align::Left ? -1.0 : note.align == Note::Align::Right ? 1.0 : 0.0;
    auto baseline = box.at(side, 1) - across(box.along) * note.size;
    for (const auto& line : words.lines) {
        if (!line.empty()) {
            const auto width = style.width(line, note.font) * note.size;
            shape.labels.push_back({line, baseline - box.along * (width * (side + 1) / 2), box.along, note.size, false, note.font});
        }
        baseline = baseline - across(box.along) * (note.size * kNoteLineStep * note.leading);
    }
}

NoteFrame around(NoteFrame box, const Vec padding)
{
    box.width += 2 * padding.x;
    box.height += 2 * padding.y;
    return box;
}

bool straight(const PathNode& from, const PathNode& to) { return from.out.x == 0 && from.out.y == 0 && to.in.x == 0 && to.in.y == 0; }

double segmentDistance(Vec p, Vec a, Vec b)
{
    const auto d = b - a;
    const auto size = dot(d, d);
    const auto t = size > 0 ? std::clamp(dot(p - a, d) / size, 0.0, 1.0) : 0.0;
    return length(p - (a + d * t));
}

} // namespace

std::vector<PathNode> nodesOf(const Note& note)
{
    if (note.path.size() > 1) return note.path;
    PathNode from;
    PathNode to;
    from.at = note.a;
    to.at = note.b;
    return {from, to};
}

Note withNodes(Note note, std::vector<PathNode> nodes)
{
    if (nodes.size() < 2) return note;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        auto& node = nodes[i];
        if (!node.automatic) continue;
        node.in = node.out = {};
        if (i == 0 || i + 1 == nodes.size()) continue;
        // Along the way from one neighbour to the other, as far as each is off.
        const auto way = unit(nodes[i + 1].at - nodes[i - 1].at);
        constexpr double kPull = 0.38;
        node.in = way * (-kPull * length(node.at - nodes[i - 1].at));
        node.out = way * (kPull * length(nodes[i + 1].at - node.at));
    }
    note.a = nodes.front().at;
    note.b = nodes.back().at;
    const auto plain = nodes.size() == 2 && straight(nodes[0], nodes[1]);
    note.path = plain ? std::vector<PathNode>{} : std::move(nodes);
    return note;
}

Vec pointOn(const PathNode& from, const PathNode& to, const double t)
{
    if (straight(from, to)) return from.at + (to.at - from.at) * t;
    const auto u = 1 - t;
    return from.at * (u * u * u) + (from.at + from.out) * (3 * u * u * t) + (to.at + to.in) * (3 * u * t * t) + to.at * (t * t * t);
}

std::vector<PathNode> withNodeAt(std::vector<PathNode> nodes, const std::size_t segment, const double t)
{
    if (segment + 1 >= nodes.size()) return nodes;
    auto& from = nodes[segment];
    auto& to = nodes[segment + 1];
    PathNode added;
    added.at = pointOn(from, to, t);
    if (!straight(from, to)) {
        const auto mix = [t](const Vec p, const Vec q) { return p + (q - p) * t; };
        const auto p1 = mix(from.at, from.at + from.out);
        const auto middle = mix(from.at + from.out, to.at + to.in);
        const auto p2 = mix(to.at + to.in, to.at);
        added.in = mix(p1, middle) - added.at;
        added.out = mix(middle, p2) - added.at;
        from.out = p1 - from.at;
        to.in = p2 - to.at;
        // From here on they are what they are, or the course would change.
        from.automatic = to.automatic = false;
    }
    nodes.insert(nodes.begin() + static_cast<std::ptrdiff_t>(segment) + 1, added);
    return nodes;
}

std::vector<Vec> flattened(const std::vector<PathNode>& nodes)
{
    std::vector<Vec> line;
    if (nodes.empty()) return line;
    line.push_back(nodes.front().at);
    for (std::size_t i = 1; i < nodes.size(); ++i) {
        const auto steps = straight(nodes[i - 1], nodes[i]) ? 1 : 32;
        for (int k = 1; k <= steps; ++k) line.push_back(pointOn(nodes[i - 1], nodes[i], static_cast<double>(k) / steps));
    }
    return line;
}

bool Note::operator==(const Note& o) const
{
    const auto same = [](Vec p, Vec q) { return p.x == q.x && p.y == q.y; };
    const auto alike = [](const Color& p, const Color& q) { return p.kind == q.kind && p.rgb == q.rgb; };
    const auto samePath = std::equal(path.begin(), path.end(), o.path.begin(), o.path.end(),
                                     [&](const PathNode& p, const PathNode& q) { return same(p.at, q.at) && same(p.in, q.in) && same(p.out, q.out) && p.automatic == q.automatic; });
    return samePath && id == o.id && page == o.page && kind == o.kind && measure == o.measure && same(a, o.a) && same(b, o.b) && same(c, o.c) && scale == o.scale
        && text == o.text && alike(color, o.color) && weight == o.weight && dashed == o.dashed && size == o.size && font == o.font && filled == o.filled && alike(fill, o.fill)
        && fillOpacity == o.fillOpacity && outlined == o.outlined && alike(outline, o.outline) && corner == o.corner && turn == o.turn && align == o.align && wrap == o.wrap
        && leading == o.leading && margin == o.margin && start == o.start && finish == o.finish && layer == o.layer;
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

std::vector<std::string> linesOf(const Note& note, const NoteStyle& style)
{
    auto lines = typedLines(note.text);
    if (note.kind != Note::Kind::Text || !(note.wrap > 0)) return lines;
    const auto fits = [&](const std::string& text) { return style.width(text, note.font) * note.size <= note.wrap * (1 + 1e-9); };
    std::vector<std::string> broken;
    for (const auto& line : lines) {
        // What holds together: a word with the space after it, or one Chinese, Japanese or
        // Korean character.
        std::vector<std::string> pieces;
        bool together = false;
        for (std::size_t i = 0; i < line.size();) {
            const auto c = static_cast<unsigned char>(line[i]);
            const auto count = std::min<std::size_t>(c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1, line.size() - i);
            const auto alone = c >= 0xE3;
            if (!together || alone) pieces.emplace_back();
            pieces.back().append(line, i, count);
            together = !alone && c != ' ';
            i += count;
        }
        const auto trimmed = [](std::string text) {
            while (!text.empty() && text.back() == ' ') text.pop_back();
            return text;
        };
        std::string current;
        for (const auto& piece : pieces) {
            if (!current.empty() && !fits(trimmed(current + piece))) {
                broken.push_back(trimmed(current));
                current.clear();
            }
            current += piece;
        }
        broken.push_back(trimmed(current));
    }
    return broken;
}

Vec NoteFrame::at(const double x, const double y) const { return centre + along * (x * width / 2) + across(along) * (y * height / 2); }
bool NoteFrame::contains(const Vec point) const
{
    const auto d = point - centre;
    return std::abs(dot(d, along)) <= width / 2 && std::abs(dot(d, across(along))) <= height / 2;
}

bool hasFrame(const Note& note) { return note.kind == Note::Kind::Text || note.kind == Note::Kind::Rectangle || note.kind == Note::Kind::Circle; }

NoteFrame frameOf(const Note& note, const NoteStyle& style)
{
    NoteFrame frame;
    frame.along = {std::cos(note.turn), std::sin(note.turn)};
    if (note.kind == Note::Kind::Circle) {
        frame.along = {1, 0};
        frame.centre = note.a;
        frame.width = frame.height = 2 * length(note.b - note.a);
    } else if (note.kind == Note::Kind::Rectangle) {
        frame.centre = (note.a + note.b) * 0.5;
        frame.width = std::abs(note.b.x - note.a.x);
        frame.height = std::abs(note.b.y - note.a.y);
    } else if (note.kind == Note::Kind::Text) {
        const auto words = layOut(note, style);
        const auto side = note.align == Note::Align::Left ? 0.5 : note.align == Note::Align::Right ? -0.5 : 0.0;
        frame.centre = note.a + frame.along * (side * words.width) - across(frame.along) * (words.height / 2);
        frame.width = words.width;
        frame.height = words.height;
        return around(frame, paddingOf(note));
    }
    return frame;
}

std::pair<Note::End, Note::End> endsOf(const Note& note)
{
    const auto usual = note.kind == Note::Kind::Arrow ? Note::End::Arrow : Note::End::None;
    return {note.start == Note::End::Usual ? usual : note.start, note.finish == Note::End::Usual ? Note::End::None : note.finish};
}

namespace {
// How long an end may be: both have room on a short line.
double endSize(const Note& note, const std::vector<Vec>& line)
{
    double whole = 0;
    for (std::size_t i = 1; i < line.size(); ++i) whole += length(line[i] - line[i - 1]);
    const auto [start, finish] = endsOf(note);
    return std::min(note.size * kNoteArrow, start != Note::End::None && finish != Note::End::None ? whole / 2 : whole);
}
// From its point to its edge.
double endRadius(const Note::End end, const double size)
{
    switch (end) {
    case Note::End::Dot:
    case Note::End::Ring: return size * 0.27;
    case Note::End::Square: return size * 0.24;
    case Note::End::Diamond: return size * 0.34;
    default: return 0;
    }
}

// Draws one end of a line that begins at its front, and shortens the line to where it meets it.
void endMark(NoteShape& shape, std::vector<Vec>& line, const Note::End end, const double size)
{
    if (end == Note::End::None || line.size() < 2 || !(size > 0)) return;
    const auto reached = [&](double distance) {
        std::size_t i = 1;
        for (; i + 1 < line.size() && length(line[i] - line[i - 1]) < distance; ++i) distance -= length(line[i] - line[i - 1]);
        return std::pair{i, line[i - 1] + unit(line[i] - line[i - 1]) * distance};
    };
    const auto shorten = [&](const double by) {
        const auto [next, start] = reached(by);
        line.erase(line.begin(), line.begin() + static_cast<std::ptrdiff_t>(next));
        line.insert(line.begin(), start);
    };
    const auto tip = line.front();
    const auto radius = endRadius(end, size);
    // It lies along the line as far as it reaches.
    const auto back = unit(reached(radius > 0 ? radius : size).second - tip);
    const auto side = across(back);
    switch (end) {
    case Note::End::Arrow:
        arrowHead(shape, tip, back, size);
        shorten(size * 0.8);
        break;
    case Note::End::Open: {
        const auto reach = size * 0.75;
        shape.marks.push_back({tip + back * reach + side * (reach * 0.5), tip, tip + back * reach - side * (reach * 0.5)});
        break;
    }
    case Note::End::Dot:
    case Note::End::Ring: {
        std::vector<Vec> rim;
        constexpr int kSteps = 36;
        for (int i = 0; i < kSteps; ++i) rim.push_back(tip + Vec{std::cos(2 * kPi * i / kSteps), std::sin(2 * kPi * i / kSteps)} * radius);
        if (end == Note::End::Dot) {
            shape.fills.push_back(std::move(rim));
        } else {
            rim.push_back(rim.front());
            shape.marks.push_back(std::move(rim));
            shorten(radius);
        }
        break;
    }
    case Note::End::Square: shape.fills.push_back({tip + (back + side) * radius, tip + (side - back) * radius, tip - (back + side) * radius, tip + (back - side) * radius}); break;
    case Note::End::Diamond: shape.fills.push_back({tip + back * radius, tip + side * radius, tip - back * radius, tip - side * radius}); break;
    case Note::End::Bar: shape.marks.push_back({tip + side * (size * 0.36), tip - side * (size * 0.36)}); break;
    case Note::End::Usual:
    case Note::End::None: break;
    }
}
} // namespace

std::vector<PathNode> drawnNodesOf(const Note& note)
{
    auto nodes = nodesOf(note);
    const auto [start, finish] = endsOf(note);
    const auto size = endSize(note, flattened(nodes));
    // Cut where the stretch at that end leaves the ring.
    const auto cut = [&](const bool first, const double radius) {
        const auto segment = first ? 0 : nodes.size() - 2;
        const auto tip = first ? nodes.front().at : nodes.back().at;
        double in = first ? 0 : 1;
        double out = first ? 1 : 0;
        if (length(pointOn(nodes[segment], nodes[segment + 1], out) - tip) <= radius) return;
        for (int i = 0; i < 40; ++i) {
            const auto middle = (in + out) / 2;
            (length(pointOn(nodes[segment], nodes[segment + 1], middle) - tip) < radius ? in : out) = middle;
        }
        nodes = withNodeAt(std::move(nodes), segment, out);
        if (first) nodes.erase(nodes.begin());
        else nodes.pop_back();
    };
    if (nodes.size() > 1 && start == Note::End::Ring) cut(true, endRadius(start, size));
    if (nodes.size() > 1 && finish == Note::End::Ring) cut(false, endRadius(finish, size));
    return nodes;
}

NoteFrame wordsOf(const Note& note, const NoteStyle& style)
{
    if (note.kind != Note::Kind::Arrow) return around(frameOf(note, style), paddingOf(note) * -1);
    const auto words = layOut(note, style);
    // Which way the line arrives at them.
    const auto line = flattened(nodesOf(note));
    const auto end = endRadius(endsOf(note).second, endSize(note, line));
    const auto gap = (note.filled ? paddingOf(note) : Vec{note.size * 0.5, note.size * 0.5}) + Vec{end, end};
    auto before = line.size() - 1;
    while (before > 0 && length(note.b - line[before]) < note.size) --before;
    const auto way = unit(note.b - line[before]);
    // Beside the tail, or over or under it when the arrow stands upright.
    NoteFrame box{note.b + Vec{(way.x < 0 ? -1 : 1) * (words.width / 2 + gap.x), 0}, {1, 0}, words.width, words.height};
    if (std::abs(way.x) < 0.35) box.centre = note.b + Vec{0, (way.y > 0 ? 1 : -1) * (words.height / 2 + gap.y)};
    return box;
}

double cornerOf(const Note& note, const NoteFrame& frame)
{
    const auto most = std::min(frame.width, frame.height) / 2;
    const auto wanted = note.corner >= 0 ? note.corner : note.kind == Note::Kind::Rectangle ? 0 : note.size * 0.75;
    return std::min(wanted, most);
}

Vec middleOf(const Note& note) { return note.kind == Note::Kind::Circle ? note.a : (note.a + note.b) * 0.5; }

NoteSize sizeOf(const Note& note, const double scale)
{
    NoteSize size;
    const auto d = note.b - note.a;
    if (note.kind == Note::Kind::Rectangle) {
        size.width = std::abs(d.x) / scale;
        size.height = std::abs(d.y) / scale;
    } else if (note.kind == Note::Kind::Circle) {
        size.diameter = 2 * length(d) / scale;
    } else if ((note.kind == Note::Kind::Line || note.kind == Note::Kind::Arrow) && note.path.empty()) {
        size.length = length(d) / scale;
    }
    return size;
}

Note withSize(Note note, const NoteSize& size, const double scale)
{
    const auto d = note.b - note.a;
    const auto along = length(d) > 0 ? d * (1 / length(d)) : Vec{1, 0};
    if (note.kind == Note::Kind::Rectangle) {
        // It turns about its middle, which moves as it grows: the corner it was begun at does not.
        const auto corner = [](const Note& n) {
            const auto centre = (n.a + n.b) * 0.5;
            const auto out = n.a - centre;
            return centre + Vec{out.x * std::cos(n.turn) - out.y * std::sin(n.turn), out.x * std::sin(n.turn) + out.y * std::cos(n.turn)};
        };
        const auto was = corner(note);
        if (size.width > 0) note.b.x = note.a.x + std::copysign(size.width * scale, d.x);
        if (size.height > 0) note.b.y = note.a.y + std::copysign(size.height * scale, d.y);
        const auto by = was - corner(note);
        note.a = note.a + by;
        note.b = note.b + by;
        note.c = note.b;
    } else if (note.kind == Note::Kind::Circle && size.diameter > 0) {
        note.b = note.a + along * (size.diameter * scale / 2);
    } else if ((note.kind == Note::Kind::Line || note.kind == Note::Kind::Arrow) && note.path.empty() && size.length > 0) {
        note.b = note.a + along * (size.length * scale);
    }
    return note;
}

std::vector<std::uint32_t> addNotes(Scene& scene, const std::vector<Note>& notes, const Scene& on, const NoteStyle& style)
{
    std::vector<std::uint32_t> ids;
    for (const auto& note : notes) {
        Item item;
        item.entity = ~0u;
        item.added = true;
        item.first = static_cast<std::uint32_t>(scene.prims.size());
        const auto line = [&](const Vec a, const Vec b) {
            Prim prim;
            prim.a = a;
            prim.b = b;
            scene.prims.push_back(prim);
        };
        const auto curve = [&](Spline spline) {
            Prim prim;
            prim.kind = Prim::Kind::Spline;
            prim.index = static_cast<std::uint32_t>(scene.splines.size());
            scene.splines.push_back(std::move(spline));
            scene.prims.push_back(prim);
        };
        if (note.kind == Note::Kind::Circle) {
            Prim prim;
            prim.kind = Prim::Kind::Arc;
            prim.a = note.a;
            prim.u = {length(note.b - note.a), 0};
            prim.v = {0, prim.u.x};
            prim.sweep = 2 * kPi;
            if (prim.u.x > 0) scene.prims.push_back(prim);
        } else if (note.kind == Note::Kind::Rectangle) {
            item.closed = true;
            const auto frame = frameOf(note, style);
            const auto outline = roundedOutline(frame, cornerOf(note, frame));
            // Each corner with as many points as the others, and the sides between them.
            const auto each = (outline.size() - 1) / 4;
            for (std::size_t corner = 0; corner < 4 && each > 0; ++corner) {
                const auto first = corner * each;
                if (each > 1) {
                    Spline spline;
                    spline.degree = 1;
                    for (std::size_t i = 0; i < each; ++i) {
                        spline.points.push_back(outline[first + i]);
                        spline.knots.push_back(static_cast<double>(i));
                    }
                    spline.knots.insert(spline.knots.begin(), 0);
                    spline.knots.push_back(static_cast<double>(each - 1));
                    curve(std::move(spline));
                }
                if (length(outline[first + each] - outline[first + each - 1]) > 1e-9 * (frame.width + frame.height)) line(outline[first + each - 1], outline[first + each]);
            }
        } else if (note.kind == Note::Kind::Line || note.kind == Note::Kind::Arrow) {
            const auto nodes = nodesOf(note);
            for (std::size_t i = 1; i < nodes.size(); ++i) {
                const auto& from = nodes[i - 1];
                const auto& to = nodes[i];
                if (length(from.out) == 0 && length(to.in) == 0) {
                    if (length(to.at - from.at) > 0) line(from.at, to.at);
                    continue;
                }
                curve({3, {0, 0, 0, 0, 1, 1, 1, 1}, {from.at, from.at + from.out, to.at + to.in, to.at}, {}});
            }
            // What points at something is not its edge.
            item.annotation = note.kind == Note::Kind::Arrow || note.dashed;
        }
        item.count = static_cast<std::uint32_t>(scene.prims.size()) - item.first;
        if (item.count == 0) continue;
        for (auto p = item.first; p < item.first + item.count; ++p) item.box.add(primBox(scene, scene.prims[p]));
        item.view = viewAt(on, middleOf(note));
        scene.box.add(item.box);
        scene.items.push_back(item);
        ids.push_back(note.id);
    }
    return ids;
}

std::vector<Vec> roundedOutline(const NoteFrame& frame, const double radius)
{
    std::vector<Vec> line;
    const auto room = std::min(frame.width, frame.height) / 2;
    const auto r = std::min(radius, room);
    if (!(r > 1e-9 * room)) {
        for (const auto& [x, y] : {std::pair{-1.0, 1.0}, std::pair{1.0, 1.0}, std::pair{1.0, -1.0}, std::pair{-1.0, -1.0}, std::pair{-1.0, 1.0}}) line.push_back(frame.at(x, y));
        return line;
    }
    // A curve that tightens, an arc, and the curve again. The curves take up to 60 % more of the
    // side than the radius, less where there is no room, and nothing when it is round all over.
    const auto smooth = std::clamp(room / r - 1, 0.0, 0.6);
    const auto reach = (1 + smooth) * r;
    const auto sweep = kPi / 2 * (1 - smooth);
    const auto arc = std::sin(sweep / 2) * r * std::numbers::sqrt2;
    const auto lean = kPi / 4 * smooth;
    const auto c = r * std::tan((kPi / 2 - sweep) / 4) * std::cos(lean);
    const auto d = c * std::tan(lean);
    const auto b = (reach - arc - c - d) / 3;
    const auto a = 2 * b;
    // The top right corner from its own point, x back along the top and y down the side.
    std::vector<Vec> corner;
    const auto curve = [&](const Vec p0, const Vec p1, const Vec p2, const Vec p3) {
        constexpr int kSteps = 8;
        for (int i = 0; i <= kSteps; ++i) {
            const auto t = static_cast<double>(i) / kSteps;
            const auto u = 1 - t;
            corner.push_back(p0 * (u * u * u) + p1 * (3 * u * u * t) + p2 * (3 * u * t * t) + p3 * (t * t * t));
        }
    };
    if (smooth > 1e-6) curve({reach, 0}, {reach - a, 0}, {reach - a - b, 0}, {reach - a - b - c, d});
    const auto steps = std::max(2, static_cast<int>(std::ceil(sweep / (kPi / 2) * 16)));
    for (int i = smooth > 1e-6 ? 1 : 0; i <= steps - (smooth > 1e-6 ? 1 : 0); ++i) {
        const auto t = (kPi / 2 - sweep) / 2 + sweep * i / steps;
        corner.push_back({r - r * std::sin(t), r - r * std::cos(t)});
    }
    if (smooth > 1e-6) curve({d, reach - a - b - c}, {0, reach - a - b}, {0, reach - a}, {0, reach});
    const auto up = across(frame.along);
    for (int i = 0; i < 4; ++i) {
        const auto x = i == 0 || i == 1 ? 1.0 : -1.0;
        const auto y = i == 0 || i == 3 ? 1.0 : -1.0;
        const auto tip = frame.at(x, y);
        const auto count = corner.size();
        for (std::size_t k = 0; k < count; ++k) {
            // Every other corner is gone round the other way.
            const auto& p = corner[i % 2 == 0 ? k : count - 1 - k];
            const auto point = tip - frame.along * (x * p.x) - up * (y * p.y);
            if (line.empty() || length(point - line.back()) > 1e-9 * room) line.push_back(point);
        }
    }
    if (length(line.front() - line.back()) > 1e-9 * room) line.push_back(line.front());
    else line.back() = line.front();
    return line;
}

Color inkOf(const Note& note)
{
    const auto words = note.kind == Note::Kind::Text || note.kind == Note::Kind::Arrow;
    if (!words || !note.filled || note.fillOpacity < 0.5 || note.color.kind == Color::Kind::Rgb || note.fill.kind != Color::Kind::Rgb) return note.color;
    const auto part = [&](const int shift) { return std::pow(static_cast<double>(note.fill.rgb >> shift & 0xFF) / 255, 2.2); };
    return {Color::Kind::Rgb, 0.2126 * part(16) + 0.7152 * part(8) + 0.0722 * part(0) > 0.4 ? 0x1D1D1Fu : 0xFFFFFFu};
}

Note onLayer(Note note, const Document& document, const LayerEdits& edits)
{
    if (note.layer < 0) return note;
    const auto index = static_cast<std::size_t>(note.layer);
    const auto color = index < edits.layers.size() ? edits.layers[index].color : index < document.layers.size() ? document.layers[index].color : Color{Color::Kind::Foreground, 0};
    if (note.color.kind != Color::Kind::Rgb) note.color = color;
    if (note.outline.kind != Color::Kind::Rgb) note.outline = color;
    return note;
}

std::vector<char> removedWith(const Document& document, const LayerEdits& edits, const std::vector<std::uint32_t>& removed)
{
    const auto gone = [&](const std::uint32_t layer) { return layer < edits.layers.size() && edits.layers[layer].removed; };
    const auto any = std::any_of(edits.layers.begin(), edits.layers.end(), [](const LayerEdit& layer) { return layer.removed; });
    if (removed.empty() && !any) return {};
    std::vector<char> flags(document.entities.size(), 0);
    for (const auto entity : removed)
        if (entity < flags.size()) flags[entity] = 1;
    if (!any) return flags;
    for (std::uint32_t i = 0; i < flags.size(); ++i) {
        // A view on a sheet is no drawing on its layer.
        if (document.entities[i].type == "VIEWPORT") continue;
        const auto it = edits.moved.find(i);
        if (gone(it == edits.moved.end() ? document.entities[i].layer : it->second)) flags[i] = 1;
    }
    return flags;
}

NoteShape shapeOf(const Note& note, const NoteStyle& style)
{
    NoteShape shape;
    switch (note.kind) {
    case Note::Kind::Line:
    case Note::Kind::Arrow: {
        auto line = flattened(nodesOf(note));
        const auto size = endSize(note, line);
        const auto [start, finish] = endsOf(note);
        endMark(shape, line, start, size);
        std::reverse(line.begin(), line.end());
        endMark(shape, line, finish, size);
        std::reverse(line.begin(), line.end());
        shape.strokes.push_back(std::move(line));
        if (note.kind == Note::Kind::Line || note.text.empty()) break;
        const auto words = layOut(note, style);
        const auto padding = paddingOf(note);
        const auto box = wordsOf(note, style);
        write(shape, note, style, words, box);
        if (note.filled) {
            const auto frame = around(box, padding);
            shape.backdrop = roundedOutline(frame, cornerOf(note, frame));
        }
        break;
    }
    case Note::Kind::Rectangle: {
        const auto frame = frameOf(note, style);
        auto outline = roundedOutline(frame, cornerOf(note, frame));
        if (note.filled) shape.backdrop = outline;
        if (note.outlined) shape.strokes.push_back(std::move(outline));
        break;
    }
    case Note::Kind::Circle: {
        const auto out = note.b - note.a;
        std::vector<Vec> rim;
        constexpr int kSteps = 180;
        for (int i = 0; i <= kSteps; ++i) {
            const auto t = 2 * kPi * (i % kSteps) / kSteps;
            rim.push_back(note.a + out * std::cos(t) + across(out) * std::sin(t));
        }
        if (note.filled) shape.backdrop = rim;
        if (note.outlined) shape.strokes.push_back(std::move(rim));
        break;
    }
    case Note::Kind::Text: {
        const auto words = layOut(note, style);
        const auto frame = frameOf(note, style);
        const auto padding = paddingOf(note);
        write(shape, note, style, words, around(frame, padding * -1));
        if (!note.filled && !note.outlined) break;
        auto outline = roundedOutline(frame, cornerOf(note, frame));
        if (note.filled) shape.backdrop = outline;
        if (note.outlined) shape.border = std::move(outline);
        break;
    }
    case Note::Kind::Dimension: {
        const auto text = dimensionText(note, style.decimals);
        const auto width = style.width(text, note.font) * note.size;
        if (note.measure == Note::Measure::Radius || note.measure == Note::Measure::Diameter) radial(shape, note, text, width);
        else linear(shape, note, text, width);
        for (auto& label : shape.labels) label.font = note.font;
        break;
    }
    }
    for (const auto* line : {&shape.backdrop, &shape.border})
        for (const auto& p : *line) shape.box.add(p);
    for (const auto& list : {&shape.strokes, &shape.marks, &shape.fills})
        for (const auto& line : *list)
            for (const auto& p : line) shape.box.add(p);
    for (const auto& label : shape.labels) {
        const auto width = style.width(label.text, label.font) * label.height;
        const auto start = label.centred ? label.at - label.along * (width / 2) : label.at;
        for (const auto x : {0.0, width})
            for (const auto y : {-0.25 * label.height, label.height * 1.1}) shape.box.add(start + label.along * x + across(label.along) * y);
    }
    return shape;
}

double distanceTo(const NoteShape& shape, const NoteStyle& style, const Vec at)
{
    auto least = 1e300;
    for (const auto* line : {&shape.border, &shape.backdrop})
        for (std::size_t i = 1; i < line->size(); ++i) least = std::min(least, segmentDistance(at, (*line)[i - 1], (*line)[i]));
    if (shape.backdrop.size() > 2) {
        // Convex and gone round one way: inside is the same side of every edge.
        bool left = false;
        bool right = false;
        for (std::size_t i = 1; i < shape.backdrop.size(); ++i) {
            const auto side = cross(shape.backdrop[i] - shape.backdrop[i - 1], at - shape.backdrop[i - 1]);
            (side > 0 ? left : right) = true;
        }
        if (!left || !right) return 0;
    }
    for (const auto* lines : {&shape.strokes, &shape.marks})
        for (const auto& line : *lines)
            for (std::size_t i = 1; i < line.size(); ++i) least = std::min(least, segmentDistance(at, line[i - 1], line[i]));
    for (const auto& fill : shape.fills)
        for (std::size_t i = 0; i < fill.size(); ++i) least = std::min(least, segmentDistance(at, fill[i], fill[(i + 1) % fill.size()]));
    for (const auto& label : shape.labels) {
        const auto width = style.width(label.text, label.font) * label.height;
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
    for (auto& node : note.path) node.at = node.at + by;
    return note;
}

} // namespace loupe::sheet
