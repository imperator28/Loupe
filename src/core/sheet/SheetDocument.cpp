#include "core/sheet/SheetDocument.h"

#include <algorithm>
#include <cmath>

namespace loupe::sheet {

double length(Vec v) { return std::hypot(v.x, v.y); }
Vec unit(Vec v)
{
    const auto size = length(v);
    return size > 0 ? v * (1 / size) : Vec{};
}

void Box::add(Vec p)
{
    minX = std::min(minX, p.x);
    minY = std::min(minY, p.y);
    maxX = std::max(maxX, p.x);
    maxY = std::max(maxY, p.y);
}
void Box::add(const Box& other)
{
    if (!other.valid()) return;
    add(Vec{other.minX, other.minY});
    add(Vec{other.maxX, other.maxY});
}

Vec Prim::at(double t) const { return a + u * std::cos(t) + v * std::sin(t); }

double Spline::first() const { return knots[static_cast<std::size_t>(degree)]; }
double Spline::last() const { return knots[points.size()]; }

Vec Spline::at(double t) const
{
    // De Boor, on weighted points when it is rational.
    const auto p = static_cast<std::size_t>(degree);
    t = std::clamp(t, first(), last());
    const auto begin = knots.begin() + static_cast<std::ptrdiff_t>(p);
    const auto end = knots.begin() + static_cast<std::ptrdiff_t>(points.size());
    auto span = static_cast<std::size_t>(std::upper_bound(begin, end, t) - knots.begin()) - 1;
    span = std::clamp(span, p, points.size() - 1);
    struct Point {
        double x, y, w;
    };
    std::array<Point, 12> d{};
    for (std::size_t j = 0; j <= p; ++j) {
        const auto index = span - p + j;
        const auto w = weights.empty() ? 1.0 : weights[index];
        d[j] = {points[index].x * w, points[index].y * w, w};
    }
    for (std::size_t r = 1; r <= p; ++r)
        for (auto j = p; j >= r; --j) {
            const auto low = knots[span - p + j];
            const auto high = knots[span + 1 + j - r];
            const auto f = high > low ? (t - low) / (high - low) : 0.0;
            d[j] = {d[j - 1].x * (1 - f) + d[j].x * f, d[j - 1].y * (1 - f) + d[j].y * f, d[j - 1].w * (1 - f) + d[j].w * f};
        }
    return {d[p].x / d[p].w, d[p].y / d[p].w};
}

std::uint32_t indexedColor(int index)
{
    constexpr std::array<std::uint32_t, 10> basic{0x000000, 0xFF0000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0000FF, 0xFF00FF, 0xFFFFFF, 0x808080, 0xC0C0C0};
    constexpr std::array<std::uint32_t, 6> greys{0x333333, 0x505050, 0x696969, 0x828282, 0xBEBEBE, 0xFFFFFF};
    if (index < 0 || index > 255) return 0xFFFFFF;
    if (index < 10) return basic[static_cast<std::size_t>(index)];
    if (index >= 250) return greys[static_cast<std::size_t>(index - 250)];
    // Twenty-four hues, each in five brightnesses, the odd ones half as strong.
    constexpr std::array<double, 5> levels{1.0, 0.65, 0.5, 0.3, 0.15};
    const auto hue = (index / 10 - 1) / 4.0;
    const auto value = levels[static_cast<std::size_t>((index % 10) / 2)];
    const auto saturation = index % 2 ? 0.5 : 1.0;
    const auto channel = [&](double n) {
        const auto k = std::fmod(n + hue, 6.0);
        const auto f = value - value * saturation * std::max(0.0, std::min({k, 4 - k, 1.0}));
        return static_cast<std::uint32_t>(std::lround(f * 255));
    };
    return channel(5) << 16 | channel(3) << 8 | channel(1);
}

double millimetresPerUnit(int insUnits)
{
    switch (insUnits) {
    case 1: return 25.4;
    case 2: return 304.8;
    case 4: return 1;
    case 5: return 10;
    case 6: return 1000;
    case 8: return 25.4e-6;
    case 9: return 0.0254;
    case 10: return 914.4;
    case 13: return 0.001;
    case 14: return 100;
    default: return 0;
    }
}

} // namespace loupe::sheet
