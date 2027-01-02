#pragma once

#include "core/sheet/SheetNotes.h"
#include "core/sheet/SheetScene.h"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QPointF>
#include <QVariantMap>

#include <array>
#include <functional>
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
    // How the selection looks, or what the tool in hand adds next: {color, fill, fillOpacity,
    // stroke, weight, dashed, size, font, bold, italic, align, corner, cornerMost, turn,
    // leading, margin, curved}, and as has<What> which of them there are to set. Empty when there
    // is nothing to set.
    Q_PROPERTY(QVariantMap look READ look NOTIFY lookChanged)
    Q_PROPERTY(QStringList colors READ colors CONSTANT)
    Q_PROPERTY(QStringList fills READ fills CONSTANT)
    Q_PROPERTY(QStringList fonts READ fonts CONSTANT)
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY selectionChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY changed)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY changed)
    // Anything removed or added, on any page.
    Q_PROPERTY(bool edited READ edited NOTIFY changed)
    Q_PROPERTY(bool showOriginal READ showOriginal WRITE setShowOriginal NOTIFY changed)
    // Text being typed: {x, y, height, text, color, centred}, in the drawing; empty for none.
    Q_PROPERTY(QVariantMap typing READ typing NOTIFY typingChanged)
    // While something is made larger, turned or rounded: what it is now, in words.
    Q_PROPERTY(QString readout READ readout NOTIFY drawingChanged)
    // How large the shape is that is selected, drawn or under the pointer: {text, x, y}, in the
    // drawing, to go under it; or empty.
    Q_PROPERTY(QVariantMap measures READ measures NOTIFY drawingChanged)
    // The unit sizes of shapes are shown and typed in. The drawing stays in its own.
    Q_PROPERTY(QString sizeUnit READ sizeUnit WRITE setSizeUnit NOTIFY lookChanged)
    Q_PROPERTY(QStringList sizeUnits READ sizeUnits NOTIFY lookChanged)
    // What the pointer snaps to: {kind, point}, or empty.
    Q_PROPERTY(QVariantMap hover READ hover NOTIFY hoverChanged)

public:
    using Vec = loupe::sheet::Vec;
    using Note = loupe::sheet::Note;

    explicit SheetEdit(QObject* parent = nullptr);

    void setPage(std::shared_ptr<const loupe::sheet::Scene> scene, loupe::sheet::Shown* shown);
    // The same page with its layers drawn another way: what is selected stays selected.
    void setScene(std::shared_ptr<const loupe::sheet::Scene> scene) { scene_ = std::move(scene); }
    void setDecimals(int decimals);
    void setUnit(const QString& unit, double millimetres);
    [[nodiscard]] QString sizeUnit() const { return sizeUnit_.isEmpty() ? unit_ : sizeUnit_; }
    void setSizeUnit(const QString& unit);
    [[nodiscard]] QStringList sizeUnits() const;
    // A size in drawing units as it is shown: in the unit for sizes, with the digits that say
    // something, or with all of them.
    Q_INVOKABLE QString sizeText(double value, bool exact = false) const;
    // Sets one ("width", "height", "diameter", "length") from what was typed: "12.5", "1/2 in".
    Q_INVOKABLE void setSize(const QString& key, const QString& typed);
    [[nodiscard]] QVariantMap measures() const;
    // Dimensions on this page that were at one scale are at another.
    void rescale(double from, double to);
    void forgetAll();

    [[nodiscard]] bool active() const noexcept { return active_; }
    void setActive(bool active);
    [[nodiscard]] QString tool() const { return tool_; }
    void setTool(const QString& tool);
    [[nodiscard]] QString hint() const;
    [[nodiscard]] QVariantMap look() const;
    [[nodiscard]] QStringList colors() const;
    [[nodiscard]] QStringList fills() const;
    [[nodiscard]] QStringList fonts() const;
    // Of the selection, or what is being typed, and of what is added after it. Keys as in `look`.
    Q_INVOKABLE void set(const QString& key, const QVariant& value);
    // To the next larger or smaller usual height of text.
    Q_INVOKABLE void stepSize(int by);
    // In front of, or behind, everything else that was added.
    Q_INVOKABLE void reorder(bool front);
    // As it would be had nothing been set.
    Q_INVOKABLE void resetLook();
    [[nodiscard]] QString readout() const { return readout_; }
    [[nodiscard]] int selectedCount() const { return static_cast<int>(selectedNotes_.size() + selectedEntities_.size()); }
    [[nodiscard]] bool canUndo() const { return !undo_.empty() || !nodes_.empty(); }
    [[nodiscard]] bool canRedo() const { return !redo_.empty(); }
    [[nodiscard]] bool edited() const { return !now_.notes.empty() || !now_.removed.empty() || !now_.layers.empty(); }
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

    // --- layers, by number: the file's as it has them, then those added ------------------------
    using LayerEdit = loupe::sheet::LayerEdit;
    [[nodiscard]] std::vector<LayerEdit> layers() const;
    // What of them is to be seen: nothing while the original is shown.
    [[nodiscard]] loupe::sheet::LayerEdits layersShown() const { return showOriginal_ ? loupe::sheet::LayerEdits{} : now_.layers; }
    [[nodiscard]] const loupe::sheet::LayerEdits& layerEdits() const { return now_.layers; }
    void setLayers(std::vector<LayerEdit> layers);
    void removeLayers(const std::vector<std::uint32_t>& layers);
    void moveSelectionTo(std::uint32_t layer);
    void selectLayer(std::uint32_t layer);
    // Where what is added next goes; -1 for a layer of its own in what is exported.
    [[nodiscard]] int drawnOn() const;
    void setDrawnOn(int layer);

    // --- the pointer, in the drawing ------------------------------------------------------
    struct Pointer final {
        Vec at;
        double tolerance{};
        bool shift{false};
        bool twice{false}; // the second press of a double click
        bool alt{false};
        double pixel{}; // one of the screen's, in the drawing
    };
    void press(const Pointer& pointer);
    void move(const Pointer& pointer, bool pressed);
    void release(const Pointer& pointer);
    void leave();
    // Ends a line that is being built click by click. False when there is none.
    bool finishLine();

    // --- handles --------------------------------------------------------------------------
    // What can be dragged on the one thing that is selected.
    enum class Grip : std::uint8_t { None, Corner, Side, Turn, Radius, Node, In, Out, Between, Place };
    struct GripPoint final {
        Grip grip{Grip::None};
        int index{};
        Vec at;
    };
    [[nodiscard]] std::vector<GripPoint> grips(double pixel) const;
    [[nodiscard]] int activeNode() const noexcept { return activeNode_; }
    // The note they belong to, as it is now.
    [[nodiscard]] std::optional<Note> gripped() const;
    [[nodiscard]] Qt::CursorShape cursor() const;

    // --- to draw --------------------------------------------------------------------------
    // This page's notes as they are now, the one being drawn or moved included.
    [[nodiscard]] std::vector<Note> notesShown() const;
    [[nodiscard]] const std::vector<Note>& notes() const { return now_.notes; }
    // Those of a page, in their layers' colours, without what is on a hidden one.
    [[nodiscard]] std::vector<Note> notesOf(std::size_t page) const;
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
    void lookChanged();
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
        loupe::sheet::LayerEdits layers;
    };
    struct Spot final {
        Vec at;
        loupe::sheet::SnapKind kind{loupe::sheet::SnapKind::None};
    };
    [[nodiscard]] Spot snapped(const Pointer& pointer, std::uint32_t except = 0) const;
    [[nodiscard]] Vec constrained(Vec from, const Spot& to, bool shift, bool square) const;
    [[nodiscard]] std::optional<std::uint32_t> noteAt(Vec at, double tolerance) const;
    [[nodiscard]] const Note* note(std::uint32_t id) const;
    [[nodiscard]] bool visible(const Note& note) const;
    [[nodiscard]] double perSizeUnit() const; // drawing units in one of the unit for sizes
    void commit(State next);
    void show();
    void apply(const QString& key, const std::function<void(Note&)>& change);
    [[nodiscard]] Note& like(Note::Kind kind) { return likes_[static_cast<std::size_t>(kind)]; }
    [[nodiscard]] const Note& like(Note::Kind kind) const { return likes_[static_cast<std::size_t>(kind)]; }
    [[nodiscard]] static Note usual(Note::Kind kind);
    void sizeLikes();
    [[nodiscard]] std::vector<const Note*> subjects() const;
    [[nodiscard]] GripPoint gripAt(const Pointer& pointer) const;
    void reshape(const Pointer& pointer);
    void addNode(const Pointer& pointer);
    void showLine(const Pointer& pointer);
    void finished(Note note);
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
    std::array<Note, 6> likes_; // how the next of each kind looks
    double baseSize_{2.5};      // height of the drawing's own words on this page
    double sizeFactor_{1};      // times that, for what is added
    int drawnOn_{-1};
    bool curved_{false};        // lines bend smoothly through their points
    State now_;
    std::vector<State> undo_;
    std::vector<State> redo_;
    std::uint32_t nextId_{1};

    std::optional<Note> draft_;
    std::vector<loupe::sheet::PathNode> nodes_; // of a line being built, those set so far
    bool pulling_{false};  // the last of them is being pulled into a curve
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
    GripPoint hoveredGrip_;
    GripPoint grip_;              // being dragged
    std::optional<Note> reshaped_; // what it makes of the note
    Note gripFrom_;
    std::vector<int> met_;        // the handles of its kind in the same place
    Vec gripOffset_;              // from the pointer to where the handle was
    int activeNode_{-1};          // whose handles are shown
    QString readout_;
    QString unit_;
    double millimetres_{1};
    QString sizeUnit_; // empty: the drawing's
    QString lastKey_;             // what was set last, and when: a slider is one step to undo
    QElapsedTimer lastSet_;
    bool over_{false};            // the pointer is over something selected
    Vec dragBy_;
    bool moving_{false};
    std::optional<loupe::sheet::Box> band_;
    bool bandTouches_{false};
    QVariantMap hover_;
};

} // namespace loupe::app::sheet
