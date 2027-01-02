#pragma once

#include "core/sheet/SheetNotes.h"

#include <QObject>
#include <QPointF>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace loupe::app::sheet {

// A length, angle or area as it is read out: the number, and its unit.
struct Reading final {
    QString number;
    QString unit;
    [[nodiscard]] QString text() const;
};

// Measuring on an opened drawing, for the same panel as the Measure tool of a 3D model: which
// kind of thing a click takes, what has been taken, what that measures, and results kept in
// the view. "auto" takes what is clicked for what it is; the others take only what they name.
class SheetMeasure final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString modeKey READ modeKey WRITE setModeName NOTIFY modeChanged)
    Q_PROPERTY(int requiredPickCount READ requiredPickCount NOTIFY modeChanged)
    Q_PROPERTY(bool multiPick READ multiPick NOTIFY modeChanged)
    Q_PROPERTY(QVariantList pickedEntities READ pickedEntities NOTIFY changed)
    Q_PROPERTY(QString resultTitle READ resultTitle NOTIFY changed)
    Q_PROPERTY(QString resultText READ resultText NOTIFY changed)
    Q_PROPERTY(QString resultUnit READ resultUnit NOTIFY changed)
    Q_PROPERTY(QVariantList resultDetails READ resultDetails NOTIFY changed)
    Q_PROPERTY(QString resultMethod READ resultMethod NOTIFY changed)
    // What to know before trusting the result.
    Q_PROPERTY(QString resultWarning READ resultWarning NOTIFY changed)
    Q_PROPERTY(QString refusal READ refusal NOTIFY changed)
    Q_PROPERTY(bool canPin READ canPin NOTIFY changed)
    // On this page: [{id, title, text, color, offset, point}], the point in the drawing.
    Q_PROPERTY(QVariantList pinnedResults READ pinnedResults NOTIFY pinnedChanged)
    // What a click would take: {kind, title, detail, eligible, reason, point}, or empty.
    Q_PROPERTY(QVariantMap hover READ hover NOTIFY hoverChanged)

public:
    using Vec = loupe::sheet::Vec;
    using Target = loupe::sheet::Target;
    using SnapKind = loupe::sheet::SnapKind;

    struct Pick final {
        Target target;            // none for a closed shape
        SnapKind snap{SnapKind::None};
        bool free{false};         // a spot on nothing in particular
        loupe::sheet::Region region;
        // On something added with the Edit tool: which, and which of its lines. An area has
        // `added` when one is part of its outline.
        std::uint32_t note{0};
        std::uint32_t part{0};
        bool added{false};
    };
    // A set of picks, measured.
    struct Outcome final {
        QString title;
        Reading value;
        QVariantList details;
        QString method;
        QString warning;
        loupe::sheet::Measurement measurement;
        bool valid{false};
    };
    struct Pin final {
        QString id;
        QString color;
        QPointF offset;
        QString mode;
        std::vector<Pick> picks;
        Outcome outcome;
        std::shared_ptr<const loupe::sheet::Scene> scene;
    };

    explicit SheetMeasure(QObject* parent = nullptr);

    // What is measured on; `words` gives a text that was clicked as it reads.
    void setPage(std::shared_ptr<const loupe::sheet::Scene> scene, const loupe::sheet::Shown* shown);
    // The same page with its layers drawn another way.
    void setScene(std::shared_ptr<const loupe::sheet::Scene> scene);
    // What was added to the page with the Edit tool, which is measured like the rest.
    void setAdded(std::function<std::vector<loupe::sheet::Note>()> added, loupe::sheet::NoteStyle style);
    // Something of that changed: what was measured on it follows, or goes with it.
    void addedChanged();
    // The page with what was added, which the picks are in.
    [[nodiscard]] const std::shared_ptr<const loupe::sheet::Scene>& scene() const { return scene_; }
    void setUnit(const QString& unit, double millimetres, bool known);
    // The drawing's scale changed.
    void remeasure();
    void setWords(std::function<QString(const loupe::sheet::Text&)> words) { words_ = std::move(words); }
    [[nodiscard]] Reading read(const loupe::sheet::Value& value) const;

    void hoverAt(Vec at, double tolerance);
    void hoverNothing();
    // `additive` adds to a total, or takes what is in it back out.
    void clickAt(Vec at, double tolerance, bool additive);

    [[nodiscard]] QString modeKey() const { return mode_; }
    Q_INVOKABLE void setModeName(const QString& mode);
    [[nodiscard]] int requiredPickCount() const;
    [[nodiscard]] bool multiPick() const;
    [[nodiscard]] QVariantList pickedEntities() const;
    [[nodiscard]] QString resultTitle() const { return outcome_.title; }
    [[nodiscard]] QString resultText() const { return outcome_.value.number; }
    [[nodiscard]] QString resultUnit() const { return outcome_.value.unit; }
    [[nodiscard]] QVariantList resultDetails() const { return outcome_.details; }
    [[nodiscard]] QString resultMethod() const { return outcome_.method; }
    [[nodiscard]] QString resultWarning() const { return outcome_.warning; }
    // The value as it is read out, or nothing.
    [[nodiscard]] QString valueText() const { return outcome_.value.text(); }
    [[nodiscard]] QString refusal() const { return refusal_; }
    [[nodiscard]] bool canPin() const { return outcome_.valid && !picks_.empty(); }
    [[nodiscard]] QVariantList pinnedResults() const;
    [[nodiscard]] QVariantMap hover() const { return hover_; }
    Q_INVOKABLE void clearPicks();
    Q_INVOKABLE void removePick(int index);
    Q_INVOKABLE void copyResult() const;
    Q_INVOKABLE void pinResult();
    Q_INVOKABLE void unpin(const QString& id);
    Q_INVOKABLE void clearPinned();
    Q_INVOKABLE void setPinColor(const QString& id, const QString& color);
    Q_INVOKABLE void setPinOffset(const QString& id, double x, double y);

    // --- to draw --------------------------------------------------------------------------
    [[nodiscard]] const std::vector<Pick>& picks() const { return picks_; }
    [[nodiscard]] const Outcome& outcome() const { return outcome_; }
    [[nodiscard]] const std::optional<Pick>& hovered() const { return hovered_; }
    [[nodiscard]] std::vector<const Pin*> pinsShown() const;
    // Where a measurement's value goes.
    [[nodiscard]] static std::optional<Vec> tagAt(const std::vector<Pick>& picks, const Outcome& outcome);

    [[nodiscard]] QVariantList state() const;
    void restoreState(const QVariantList& pins);
    void forgetAll();

signals:
    void modeChanged();
    void changed();
    void hoverChanged();
    void pinnedChanged();

private:
    [[nodiscard]] std::optional<Pick> pickAt(Vec at, double tolerance, QString* reason) const;
    [[nodiscard]] std::optional<Pick> pickIn(Vec at, double tolerance, QString* reason) const;
    [[nodiscard]] QVariantMap describe(const Pick& pick) const;
    [[nodiscard]] Outcome evaluate(const loupe::sheet::Scene& scene, const QString& mode, const std::vector<Pick>& picks) const;
    [[nodiscard]] static bool same(const Pick& a, const Pick& b);
    void refresh();
    void freshen(bool anyway = false);
    [[nodiscard]] bool follow(Pick& pick, const loupe::sheet::Scene& before) const;
    Pin* pin(const QString& id);

    std::shared_ptr<const loupe::sheet::Scene> page_; // as the file has it
    std::shared_ptr<loupe::sheet::Scene> both_;       // and with what was added, when there is any
    std::shared_ptr<const loupe::sheet::Scene> scene_; // one of these
    std::vector<std::uint32_t> ids_; // of what was added, in the order of its items
    std::function<std::vector<loupe::sheet::Note>()> added_;
    std::vector<loupe::sheet::Note> addedNow_;
    loupe::sheet::NoteStyle style_;
    bool stale_{false};
    const loupe::sheet::Shown* shown_{};
    std::function<QString(const loupe::sheet::Text&)> words_;
    QString mode_{QStringLiteral("auto")};
    std::vector<Pick> picks_;
    QString text_; // clicked
    Outcome outcome_;
    QString refusal_;
    std::optional<Pick> hovered_;
    QVariantMap hover_;
    std::vector<Pin> pins_;
    QVariantList waiting_; // pins from before a restart, on pages not shown yet
    int pinCounter_{};
    QString unit_{QStringLiteral("mm")};
    double millimetres_{1};
    bool unitKnown_{true};
};

} // namespace loupe::app::sheet
