#include "app/edit/AssemblyEditor.h"

#include <QFile>
#include <QSaveFile>
#include <QtMath>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>

namespace loupe::app::edit {
namespace {

constexpr qsizetype kMaximumUndo = 100;

QVector3D toVector3D(const Vector& vector)
{
    return {static_cast<float>(vector[0]), static_cast<float>(vector[1]), static_cast<float>(vector[2])};
}

double length(const Vector& v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
double dot(const Vector& a, const Vector& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vector cross(const Vector& a, const Vector& b)
{
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

Vector normalized(Vector v)
{
    const auto size = length(v);
    if (size < 1e-12) return {0.0, 0.0, 0.0};
    for (auto& value : v) value /= size;
    // A direction read off a display mesh is a hair off the axis it is meant to be along,
    // which would leave every coordinate of the exported file a hair off too.
    for (std::size_t axis = 0; axis < 3; ++axis) {
        if (std::abs(std::abs(v[axis]) - 1.0) < 1e-9 || std::hypot(v[(axis + 1) % 3], v[(axis + 2) % 3]) < 2e-5) {
            const auto sign = v[axis] < 0.0 ? -1.0 : 1.0;
            v = {0.0, 0.0, 0.0};
            v[axis] = sign;
            break;
        }
    }
    return v;
}

// `v` less its part along the unit vector `axis`.
Vector across(const Vector& v, const Vector& axis)
{
    const auto along = dot(v, axis);
    return normalized({v[0] - along * axis[0], v[1] - along * axis[1], v[2] - along * axis[2]});
}

// Turned about a unit axis; quarter turns come out exact.
Vector turned(const Vector& v, const Vector& axis, const double degrees)
{
    const auto quarter = std::remainder(degrees, 90.0) == 0.0;
    const auto radians = qDegreesToRadians(degrees);
    const auto cosine = quarter ? std::round(std::cos(radians)) : std::cos(radians);
    const auto sine = quarter ? std::round(std::sin(radians)) : std::sin(radians);
    const auto side = cross(axis, v);
    const auto along = dot(axis, v) * (1.0 - cosine);
    return {v[0] * cosine + side[0] * sine + axis[0] * along, v[1] * cosine + side[1] * sine + axis[1] * along,
            v[2] * cosine + side[2] * sine + axis[2] * along};
}

} // namespace

quint64 editClock()
{
    static quint64 count = 0;
    return ++count;
}

void AssemblyEditor::open(const QByteArray& snapshotJson, const QJsonObject& saved)
{
    edits_.setSource(snapshotJson);
    undo_.clear();
    redo_.clear();
    say(edits_.fromJson(saved) ? QString{} : tr("The changes saved for this assembly no longer fit it, so they were left out."));
    ++revision_;
    emit changed();
}

void AssemblyEditor::close() { open({}, {}); }

void AssemblyEditor::say(const QString& message)
{
    if (message_ == message) return;
    message_ = message;
    emit messageChanged();
}

bool AssemblyEditor::apply(const AssemblyEdits::State& before, const AssemblyEdits::Result& result)
{
    say(result.message);
    if (!result.changed) return false;
    undo_.append({before, editClock()});
    if (undo_.size() > kMaximumUndo) undo_.removeFirst();
    redo_.clear();
    emit edited();
    ++revision_;
    emit treeChanged();
    emit changed();
    emit editsChanged();
    if (!result.nodes.isEmpty()) emit selectRequested(result.nodes);
    return true;
}

void AssemblyEditor::restore(const AssemblyEdits::State& state)
{
    const auto& current = edits_.state();
    const bool tree = current.children != state.children || current.groups != state.groups || current.ownDefinitions != state.ownDefinitions
        || current.definitionNames != state.definitionNames || current.instanceNames != state.instanceNames;
    edits_.setState(state);
    say({});
    ++revision_;
    if (tree) emit treeChanged();
    emit changed();
    emit editsChanged();
}

void AssemblyEditor::dropRedo()
{
    if (redo_.isEmpty()) return;
    redo_.clear();
    emit changed();
}

bool AssemblyEditor::undo()
{
    if (undo_.isEmpty()) return false;
    const auto step = undo_.takeLast();
    redo_.append({edits_.state(), step.stamp});
    restore(step.state);
    return true;
}

bool AssemblyEditor::redo()
{
    if (redo_.isEmpty()) return false;
    const auto step = redo_.takeLast();
    undo_.append({edits_.state(), step.stamp});
    restore(step.state);
    return true;
}

// Each reads the state first: arguments of one call have no order.
#define LOUPE_EDIT(call)                       \
    const auto before = edits_.state();        \
    const auto result = edits_.call;           \
    return apply(before, result)

bool AssemblyEditor::rename(const QString& id, const QString& name, const bool onlyThisInstance) { LOUPE_EDIT(rename(id, name, onlyThisInstance)); }
bool AssemblyEditor::moveInto(const QStringList& ids, const QString& target) { LOUPE_EDIT(move(ids, target, {})); }
bool AssemblyEditor::moveUp(const QStringList& ids) { LOUPE_EDIT(moveUp(ids)); }
bool AssemblyEditor::dissolve(const QStringList& ids) { LOUPE_EDIT(dissolve(ids)); }
bool AssemblyEditor::flatten(const QString& id) { LOUPE_EDIT(flatten(id)); }
bool AssemblyEditor::makeUnique(const QString& id) { LOUPE_EDIT(makeUnique(id)); }

#undef LOUPE_EDIT

void AssemblyEditor::revertName(const QString& id)
{
    const auto before = edits_.state();
    const auto result = edits_.revertName(id);
    apply(before, result);
}

void AssemblyEditor::resetStructure()
{
    const auto before = edits_.state();
    const auto result = edits_.resetStructure();
    apply(before, result);
}

bool AssemblyEditor::moveBeside(const QStringList& ids, const QString& sibling, const bool after)
{
    const auto parent = edits_.parentOf(sibling);
    auto next = sibling;
    if (after) {
        const auto siblings = edits_.childrenOf(parent);
        next = siblings.value(siblings.indexOf(sibling) + 1);
    }
    const auto before = edits_.state();
    const auto result = edits_.move(ids, parent, next);
    return apply(before, result);
}

QString AssemblyEditor::group(const QStringList& ids)
{
    const auto before = edits_.state();
    const auto result = edits_.group(ids, tr("New sub-assembly"));
    return apply(before, result) ? result.nodes.value(0) : QString{};
}

QString AssemblyEditor::addEmptyGroup(const QString& parent)
{
    const auto before = edits_.state();
    const auto result = edits_.addEmptyGroup(parent, tr("New sub-assembly"));
    return apply(before, result) ? result.nodes.value(0) : QString{};
}

bool AssemblyEditor::canDrop(const QStringList& ids, const QString& target, const bool into) const
{
    if (ids.isEmpty() || (into ? !edits_.isAssembly(target) : !edits_.canMove(target))) return false;
    const auto owner = into ? target : edits_.parentOf(target);
    return std::ranges::all_of(ids, [&](const QString& id) {
        return edits_.canMove(id) && (owner.isEmpty() || !edits_.contains(id, owner)) && (into || id != target);
    });
}

QVariantList AssemblyEditor::moveTargets(const QStringList& ids) const
{
    QVariantList targets;
    for (const auto& id : edits_.assemblies()) {
        if (!canDrop(ids, id, true)) continue;
        int depth = 0;
        for (auto parent = edits_.visibleParentOf(id); !parent.isEmpty(); parent = edits_.visibleParentOf(parent)) ++depth;
        const bool current = std::ranges::all_of(ids, [&](const QString& node) { return edits_.visibleParentOf(node) == id; });
        targets.append(QVariantMap{{QStringLiteral("nodeId"), id}, {QStringLiteral("name"), edits_.displayName(id)},
                                   {QStringLiteral("depth"), depth}, {QStringLiteral("current"), current}});
    }
    return targets;
}

bool AssemblyEditor::exportNames(const QUrl& file)
{
    QSaveFile output(file.toLocalFile());
    // The mark at the start is what makes Excel read it as UTF-8.
    const auto csv = QByteArray("\xEF\xBB\xBF") + edits_.namesCsv().toUtf8();
    const bool saved = output.open(QIODevice::WriteOnly) && output.write(csv) == csv.size() && output.commit();
    say(saved ? tr("Names saved. Fill in the second column, then import the list.") : tr("The list could not be saved there."));
    return saved;
}

bool AssemblyEditor::importNames(const QUrl& file)
{
    QFile input(file.toLocalFile());
    if (!input.open(QIODevice::ReadOnly) || input.size() > 16 * 1024 * 1024) {
        say(tr("The list could not be read."));
        return false;
    }
    const auto before = edits_.state();
    const auto result = edits_.applyNamesCsv(QString::fromUtf8(input.readAll()));
    return apply(before, result);
}

// Datum -------------------------------------------------------------------------------------

void AssemblyEditor::setDatum(Datum datum)
{
    if (datum.mode.isEmpty()) datum = {};
    if (datum == this->datum()) return;
    const auto before = edits_.state();
    auto state = before;
    state.datum = datum;
    edits_.setState(state);
    undo_.append({before, editClock()});
    if (undo_.size() > kMaximumUndo) undo_.removeFirst();
    redo_.clear();
    emit edited();
    say({});
    ++revision_;
    emit changed();
    emit editsChanged();
}

namespace {

Datum started(Datum datum)
{
    if (datum.mode.isEmpty()) datum.mode = QStringLiteral("move");
    return datum;
}

} // namespace

void AssemblyEditor::setDatumMode(const QString& mode)
{
    if (mode != QStringLiteral("move") && mode != QStringLiteral("axes")) return clearDatum();
    auto next = datum();
    next.mode = mode;
    setDatum(next);
}

void AssemblyEditor::setDatumOrigin(const double x, const double y, const double z)
{
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return;
    auto next = started(datum());
    // A pick comes in single precision: 0.0000012 is that, not where the corner is.
    const auto tidy = [](const double value) { const auto rounded = std::round(value * 1e4) / 1e4; return rounded == 0.0 ? 0.0 : rounded; };
    next.origin = {tidy(x), tidy(y), tidy(z)};
    setDatum(next);
}

void AssemblyEditor::matchDatum(const QVector3D& origin, const QVector3D& xAxis, const QVector3D& zAxis)
{
    const auto x = xAxis.normalized();
    const auto z = zAxis.normalized();
    if (x.isNull() || z.isNull() || std::abs(QVector3D::dotProduct(x, z)) > 1e-3F || !std::isfinite(origin.lengthSquared())) return;
    auto next = started(datum());
    const auto tidy = [](const float value) { const auto rounded = std::round(value * 1e4) / 1e4; return rounded == 0.0 ? 0.0 : rounded; };
    next.origin = {tidy(origin.x()), tidy(origin.y()), tidy(origin.z())};
    next.xAxis = {x.x(), x.y(), x.z()};
    next.zAxis = {z.x(), z.y(), z.z()};
    setDatum(next);
}

namespace {

int axisIndex(const QString& axis)
{
    return axis == QStringLiteral("x") ? 0 : axis == QStringLiteral("y") ? 1 : axis == QStringLiteral("z") ? 2 : -1;
}

std::optional<Datum> aligned(Datum datum, const QString& axisName, const QVector3D& vector, const QString& keptName)
{
    const auto direction = normalized({vector.x(), vector.y(), vector.z()});
    const auto axis = axisIndex(axisName);
    const auto kept = axisIndex(keptName);
    if (length(direction) < 0.5 || axis < 0 || axis == kept) return std::nullopt;
    std::array<Vector, 3> frame{datum.xAxis, datum.yAxis(), datum.zAxis};
    const auto next = (axis + 1) % 3;
    const auto last = (axis + 2) % 3;
    if (kept >= 0) {
        if (std::abs(dot(direction, frame[kept])) > 0.9999) return std::nullopt;
        frame[axis] = across(direction, frame[kept]);
        if (kept == next) frame[last] = normalized(cross(frame[axis], frame[next]));
        else frame[next] = normalized(cross(frame[last], frame[axis]));
    } else {
        // The next axis stays where it was as far as it can, or else the last one does.
        const auto still = std::abs(dot(frame[next], direction)) < 0.999 ? frame[next] : cross(frame[last], direction);
        frame[axis] = direction;
        frame[next] = across(still, direction);
        frame[last] = normalized(cross(frame[axis], frame[next]));
    }
    datum.xAxis = frame[0];
    datum.zAxis = frame[2];
    return datum;
}

} // namespace

QVariantMap AssemblyEditor::alignedDatum(const QString& axis, const QVector3D& direction, const QString& kept) const
{
    const auto next = aligned(datum(), axis, direction, kept);
    if (!next) return {};
    return {{QStringLiteral("x"), toVector3D(next->xAxis)}, {QStringLiteral("y"), toVector3D(next->yAxis())},
            {QStringLiteral("z"), toVector3D(next->zAxis)}};
}

bool AssemblyEditor::alignDatum(const QString& axis, const QVector3D& direction, const QString& kept)
{
    const auto next = aligned(started(datum()), axis, direction, kept);
    if (!next) {
        say(tr("That direction is along the axis already set. Pick one that lies across it."));
        return false;
    }
    setDatum(*next);
    return true;
}

void AssemblyEditor::setDatumAngles(const double x, const double y, const double z)
{
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return;
    auto next = started(datum());
    // The datum's own turn about the file's X, then Y, then Z axis.
    const auto turn = [&](Vector vector) {
        vector = turned(vector, {1.0, 0.0, 0.0}, x);
        vector = turned(vector, {0.0, 1.0, 0.0}, y);
        return normalized(turned(vector, {0.0, 0.0, 1.0}, z));
    };
    next.zAxis = turn({0.0, 0.0, 1.0});
    next.xAxis = across(turn({1.0, 0.0, 0.0}), next.zAxis);
    setDatum(next);
}

void AssemblyEditor::turnDatum(const QString& axis, const double degrees)
{
    auto next = started(datum());
    const auto about = axis == QStringLiteral("x") ? next.xAxis : axis == QStringLiteral("y") ? next.yAxis() : next.zAxis;
    const auto x = turned(next.xAxis, about, degrees);
    next.zAxis = normalized(turned(next.zAxis, about, degrees));
    next.xAxis = across(x, next.zAxis);
    setDatum(next);
}

void AssemblyEditor::clearDatum() { setDatum({}); }

QVector3D AssemblyEditor::datumOrigin() const { return toVector3D(datum().origin); }
QVector3D AssemblyEditor::datumX() const { return toVector3D(datum().xAxis); }
QVector3D AssemblyEditor::datumY() const { return toVector3D(datum().yAxis()); }
QVector3D AssemblyEditor::datumZ() const { return toVector3D(datum().zAxis); }
QVector3D AssemblyEditor::datumShift() const { return toVector3D(datum().pointFromFile({0.0, 0.0, 0.0})); }

// The turn about X, then Y, then Z that takes the axes to x, y and z: R = Rz Ry Rx has them
// as its columns.
static QVector3D anglesTo(const Vector& x, const Vector& y, const Vector& z)
{
    const auto pitch = std::asin(std::clamp(-x[2], -1.0, 1.0));
    double roll = 0.0;
    double yaw = 0.0;
    if (std::abs(x[2]) < 0.9999999) {
        roll = std::atan2(y[2], z[2]);
        yaw = std::atan2(x[1], x[0]);
    } else {
        yaw = std::atan2(-y[0], y[1]);
    }
    const auto degrees = [](const double radians) {
        const auto value = std::round(qRadiansToDegrees(radians) * 1e6) / 1e6;
        return static_cast<float>(value == 0.0 ? 0.0 : value);
    };
    return {degrees(roll), degrees(pitch), degrees(yaw)};
}

QVector3D AssemblyEditor::datumAngles() const { return anglesTo(datum().xAxis, datum().yAxis(), datum().zAxis); }

QVector3D AssemblyEditor::modelAngles() const
{
    // The other way round from the axes.
    const auto& at = datum();
    return anglesTo(at.directionFromFile({1.0, 0.0, 0.0}), at.directionFromFile({0.0, 1.0, 0.0}), at.directionFromFile({0.0, 0.0, 1.0}));
}

void AssemblyEditor::setReadInDatum(const bool read)
{
    if (readInDatum_ == read) return;
    readInDatum_ = read;
    ++revision_;
    emit changed();
}

QVector3D AssemblyEditor::pointInDatum(const QVector3D& point) const
{
    return readInDatum() ? toVector3D(datum().pointFromFile({point.x(), point.y(), point.z()})) : point;
}

} // namespace loupe::app::edit
