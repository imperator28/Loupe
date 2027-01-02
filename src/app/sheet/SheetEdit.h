#pragma once

#include "core/sheet/SheetNotes.h"
#include "core/sheet/SheetScene.h"

#include <QJsonObject>
#include <QObject>
#include <QPointF>
#include <QVariantMap>

#include <memory>
#include <optional>
#include <vector>

namespace loupe::app::sheet {

// The Edit tool of an opened drawing: takes entities out, and adds dimensions, text, arrows and
// plain shapes. The file itself is never changed; what was done is kept beside it, can be
// undone step by step, and goes into what is exported.
class SheetEdit final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY toolChanged)
    // "select", "dimension", "text", "arrow", "line", "rectangle" or "circle".
    Q_PROPERTY(QString tool READ tool WRITE setTool NOTIFY toolChanged)
    // What to do next, one sentence.
    Q_PROPERTY(QString hint READ hint NOTIFY stepChanged)
    // How new things look, and what is selected: setting one changes the selection too.
    Q_PROPERTY(QString color READ color WRITE setColor NOTIFY styleChanged) // "ink" or "#rrggbb"
    Q_PROPERTY(QStringList colors READ colors CONSTANT)
    Q_PROPERTY(double weight READ weight WRITE setWeight NOTIFY styleChanged) // mm
    Q_PROPERTY(bool dashed READ dashed WRITE setDashed NOTIFY styleChanged)
    Q_PROPERTY(QString size READ size WRITE setSize NOTIFY styleChanged) // "s", "m", "l"
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY selectionChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY changed)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY changed)
    // Anything removed or added, on any page.
    Q_PROPERTY(bool edited READ edited NOTIFY changed)
    Q_PROPERTY(bool showOriginal READ showOriginal WRITE setShowOriginal NOTIFY changed)
    // Text being typed: {x, y, height, text, color, centred}, in the drawing; empty for none.
    Q_PROPERTY(QVariantMap typing READ typing NOTIFY typingChanged)
    // What the pointer snaps to: {kind, point}, or empty.
    Q_PROPERTY(QVariantMap hover READ hover NOTIFY hoverChanged)

public:
    using Vec = loupe::sheet::Vec;
    using Note = loupe::sheet::Note;

    explicit SheetEdit(QObject* parent = nullptr);

    void setPage(std::shared_ptr<const loupe::sheet::Scene> scene, loupe::sheet::Shown* shown);
    void setDecimals(int decimals);
    // Dimensions on this page that were at one scale are at another.
    void rescale(double from, double to);
    void forgetAll();

    [[nodiscard]] bool active() const noexcept { return active_; }
    void setActive(bool active);
    [[nodiscard]] QString tool() const { return tool_; }
    void setTool(const QString& tool);
    [[nodiscard]] QString hint() const;
    [[nodiscard]] QString color() const;
    void setColor(const QString& color);
    [[nodiscard]] QStringList colors() const;
    [[nodiscard]] double weight() const { return like_.weight; }
    void setWeight(double weight);
    [[nodiscard]] bool dashed() const { return like_.dashed; }
    void setDashed(bool dashed);
    [[nodiscard]] QString size() const { return size_; }
    void setSize(const QString& size);
    [[nodiscard]] int selectedCount() const { return static_cast<int>(selectedNotes_.size() + selectedEntities_.size()); }
    [[nodiscard]] bool canUndo() const { return !undo_.empty(); }
    [[nodiscard]] bool canRedo() const { return !redo_.empty(); }
    [[nodiscard]] bool edited() const { return !now_.notes.empty() || !now_.removed.empty(); }
    [[nodiscard]] bool showOriginal() const noexcept { return showOriginal_; }
    void setShowOriginal(bool original);
    [[nodiscard]] QVariantMap typing() const;
    [[nodiscard]] QVariantMap hover() const { return hover_; }

    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void removeSelection();
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void finishTyping(const QString& text);
    Q_INVOKABLE void cancelTyping();
    // As it is typed, so that whatever ends the typing keeps it.
    Q_INVOKABLE void typed(const QString& text);
    void settleTyping();
    // Steps back: out of typing, what is being drawn, the selection, the tool. False when there
    // was nothing to step back from.
    Q_INVOKABLE bool stepBack();

    // --- the pointer, in the drawing ------------------------------------------------------
    struct Pointer final {
        Vec at;
        double tolerance{};
        bool shift{false};
        bool twice{false}; // the second press of a double click
    };
    void press(const Pointer& pointer);
    void move(const Pointer& pointer, bool pressed);
    void release(const Pointer& pointer);
    void leave();

    // --- to draw --------------------------------------------------------------------------
    // This page's notes as they are now, the one being drawn or moved included.
    [[nodiscard]] std::vector<Note> notesShown() const;
    [[nodiscard]] const std::vector<Note>& notes() const { return now_.notes; }
    [[nodiscard]] std::vector<char> removedFlags() const;
    [[nodiscard]] const loupe::sheet::NoteStyle& style() const { return style_; }
    [[nodiscard]] const std::vector<std::uint32_t>& selectedNotes() const { return selectedNotes_; }
    [[nodiscard]] const std::vector<std::uint32_t>& selectedEntities() const { return selectedEntities_; }
    [[nodiscard]] std::optional<loupe::sheet::Box> band() const { return band_; }
    [[nodiscard]] bool bandTouches() const { return bandTouches_; }
    // Under the pointer with the Select tool: a click takes it.
    [[nodiscard]] std::optional<std::uint32_t> hoveredNote() const { return hoveredNote_; }
    [[nodiscard]] std::optional<std::uint32_t> hoveredEntity() const { return hoveredEntity_; }

    // --- kept with the file ---------------------------------------------------------------
    [[nodiscard]] QJsonObject toJson(const loupe::sheet::Document& document) const;
    void fromJson(const QJsonObject& json, const loupe::sheet::Document& document);

signals:
    void toolChanged();
    void stepChanged();
    void styleChanged();
    void selectionChanged();
    void changed();        // what is removed or added
    void removedChanged(); // what of the file is shown
    void typingChanged();
    void hoverChanged();
    void drawingChanged(); // only what this draws: the pointer moved

private:
    struct State final {
        std::vector<Note> notes;
        std::vector<std::uint32_t> removed; // entities, in order
    };
    struct Spot final {
        Vec at;
        loupe::sheet::SnapKind kind{loupe::sheet::SnapKind::None};
    };
    [[nodiscard]] Spot snapped(const Pointer& pointer) const;
    [[nodiscard]] Vec constrained(Vec from, const Spot& to, bool shift, bool square) const;
    [[nodiscard]] std::optional<std::uint32_t> noteAt(Vec at, double tolerance) const;
    [[nodiscard]] const Note* note(std::uint32_t id) const;
    void commit(State next);
    void show();
    void applyStyle(const std::function<void(Note&)>& change);
    void begin(const Pointer& pointer, const Spot& spot);
    void extend(const Pointer& pointer, const Spot& spot);
    bool advance(const Pointer& pointer, const Spot& spot); // true when the note is done
    void finishDraft();
    void dropDraft();
    void select(std::vector<std::uint32_t> notes, std::vector<std::uint32_t> entities);

    std::shared_ptr<const loupe::sheet::Scene> scene_;
    loupe::sheet::Shown* shown_{};
    loupe::sheet::NoteStyle style_;
    bool active_{false};
    bool showOriginal_{false};
    QString tool_{QStringLiteral("select")};
    Note like_; // colour, weight, dashes and size of what is added next
    QString size_{QStringLiteral("m")};
    double baseSize_{2.5}; // what "m" is on this page
    State now_;
    std::vector<State> undo_;
    std::vector<State> redo_;
    std::uint32_t nextId_{1};

    std::optional<Note> draft_;
    int step_{0};          // of the note being drawn: 1 once it has its first point
    bool pressed_{false};
    bool dragged_{false};
    bool begun_{false};    // by the press that is still down
    Pointer pressedAt_;
    std::optional<Note> typed_; // the note whose text is being typed
    bool typedIsNew_{false};
    std::vector<std::uint32_t> selectedNotes_;
    std::vector<std::uint32_t> selectedEntities_;
    std::optional<std::uint32_t> hoveredNote_;
    std::optional<std::uint32_t> hoveredEntity_;
    Vec dragBy_;
    bool moving_{false};
    std::optional<loupe::sheet::Box> band_;
    bool bandTouches_{false};
    QVariantMap hover_;
};

} // namespace loupe::app::sheet
