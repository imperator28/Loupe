#pragma once

#include "app/sheet/SheetEdit.h"
#include "app/sheet/SheetMeasure.h"
#include "app/sheet/SheetText.h"
#include "core/sheet/SheetScene.h"

#include <QAbstractListModel>
#include <QColor>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QUrl>
#include <QVariantMap>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <optional>

namespace loupe::app::sheet {

// A drawing opened in a tab: one page of it put in place, and its words laid out.
struct PageScene final {
    loupe::sheet::Scene scene;
    struct Words final {
        std::uint32_t item{};
        TextPiece piece;
    };
    std::vector<Words> words;
};

struct SheetPrint;
class SheetController;

// The layers with something on the page shown, and those added. What is changed about them is a
// step of the Edit tool's. Layers are named by number, which stays when rows are sorted anew.
class SheetLayers final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(int hiddenCount READ hiddenCount NOTIFY changed)
    // The lines a layer can be drawn in, by name.
    Q_PROPERTY(QStringList lines READ lines NOTIFY changed)
    // The layer things are added to, or -1.
    Q_PROPERTY(int drawnOn READ drawnOn WRITE setDrawnOn NOTIFY changed)
public:
    enum Role { NameRole = Qt::UserRole + 1, ColorRole, ShownRole, NumberRole, LineRole, FixedRole };
    explicit SheetLayers(SheetController& owner);
    [[nodiscard]] int count() const noexcept { return static_cast<int>(rows_.size()); }
    [[nodiscard]] int hiddenCount() const;
    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;
    Q_INVOKABLE void setShown(int row, bool shown);
    Q_INVOKABLE void showOnly(int row);
    Q_INVOKABLE void showAll();
    [[nodiscard]] QStringList lines() const;
    [[nodiscard]] int drawnOn() const;
    void setDrawnOn(int layer);
    // A new one, which things are added to from now on. Its number.
    Q_INVOKABLE int add();
    // Why it cannot have that name, or nothing when it has it now.
    Q_INVOKABLE QString rename(int layer, const QString& name);
    // "ink" or "#RRGGBB"; of `lines` by its place there.
    Q_INVOKABLE void setColor(const QVariantList& layers, const QString& color);
    Q_INVOKABLE void setLine(const QVariantList& layers, int line);
    // With everything on them, on every page.
    Q_INVOKABLE void remove(const QVariantList& layers);
    Q_INVOKABLE void moveSelectionTo(int layer);
    Q_INVOKABLE void selectOn(int layer);
    Q_INVOKABLE [[nodiscard]] int rowOf(int layer) const;
    // `keep`: what is in the list stays in it, even with nothing left on it.
    void reset(bool keep = false);
signals:
    void changed();

private:
    void refresh();
    [[nodiscard]] QString nameOf(std::uint32_t layer) const;
    [[nodiscard]] std::vector<std::int32_t> lineNumbers() const;
    void change(const QVariantList& layers, const std::function<void(loupe::sheet::LayerEdit&)>& how);
    SheetController& owner_;
    std::vector<std::uint32_t> rows_; // into Document::layers, by name
};

// A DXF or DWG file open in a tab: its pages, layers and units, and what is measured on it.
// The file is read on another thread and is never changed.
class SheetController final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool ready READ ready NOTIFY pageChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    // [{name, detail}], in the order of the file's tabs: its model, then its sheets.
    Q_PROPERTY(QVariantList pages READ pages NOTIFY pagesChanged)
    Q_PROPERTY(int page READ page WRITE setPage NOTIFY pageChanged)
    Q_PROPERTY(QObject* layers READ layersObject CONSTANT)
    // What one drawing unit is: "mm", "cm", "m", "in", "ft" or "µm".
    Q_PROPERTY(QString unit READ unit WRITE setUnit NOTIFY unitChanged)
    Q_PROPERTY(bool unitKnown READ unitKnown NOTIFY unitChanged)
    // What the user should know about the file before trusting it, one sentence each.
    Q_PROPERTY(QStringList notes READ notes NOTIFY pagesChanged)
    // Dimensions whose text was typed and disagrees with what they measure, on this page.
    Q_PROPERTY(int typedOverCount READ typedOverCount NOTIFY pageChanged)
    // What is measured on it (SheetMeasure).
    Q_PROPERTY(QObject* measure READ measureObject CONSTANT)
    // What is taken out and added (SheetEdit).
    Q_PROPERTY(QObject* edit READ editObject CONSTANT)
    // How many times its size this page is drawn: 4 for 4:1, 0.1 for 1:10. Going by the page's
    // dimensions until it is set.
    Q_PROPERTY(double scale READ scale WRITE setScale NOTIFY scaleChanged)
    Q_PROPERTY(QString scaleNote READ scaleNote NOTIFY scaleChanged)
    Q_PROPERTY(bool exporting READ exporting NOTIFY exportingChanged)

public:
    using Document = loupe::sheet::Document;
    using Scene = loupe::sheet::Scene;
    using Vec = loupe::sheet::Vec;

    explicit SheetController(QObject* parent = nullptr);
    ~SheetController() override;

    [[nodiscard]] static bool opens(const QString& path);

    // Reads the file; opened() or failed() follows.
    void open(const QString& path);
    void close();

    [[nodiscard]] bool ready() const noexcept { return current_ != nullptr; }
    [[nodiscard]] bool loading() const noexcept { return loading_; }
    [[nodiscard]] QVariantList pages() const;
    [[nodiscard]] int page() const noexcept { return page_; }
    void setPage(int page);
    [[nodiscard]] double scale() const;
    void setScale(double scale);
    [[nodiscard]] QString scaleNote() const;
    // What was measured last is really this long, in the unit it is shown in.
    Q_INVOKABLE void setScaleFromLength(double length);
    [[nodiscard]] QObject* editObject() noexcept { return &edit_; }
    [[nodiscard]] SheetEdit& edit() noexcept { return edit_; }

    // --- other files. Each ends with exported(). ------------------------------------------
    [[nodiscard]] bool exporting() const noexcept { return exporting_; }
    // Beside the opened file, with "edited" in its name.
    Q_INVOKABLE [[nodiscard]] QUrl suggestedFile(const QString& suffix) const;
    // The whole file, every page and layer, with what was taken out and added.
    Q_INVOKABLE void exportDxf(const QUrl& to);
    // What is shown; `paper` as for writePdf().
    Q_INVOKABLE void exportPdf(const QUrl& to, bool allPages, const QString& paper);
    // A picture on a transparent background: of a part of the page, or with no width all of
    // it. To the clipboard when `to` is empty. `format`: "png", or "svg" or "pdf" for lines.
    Q_INVOKABLE void capturePicture(const QUrl& to, double x, double y, double width, double height, double viewPixels, const QString& lines, const QString& format = QStringLiteral("png"));

    // What is done to this file, to be kept with it, and given back before opened().
    [[nodiscard]] QJsonObject edits() const;
    void setEdits(const QJsonObject& edits) { pendingEdits_ = edits; }
    [[nodiscard]] QObject* layersObject() noexcept { return &layers_; }
    [[nodiscard]] QString unit() const { return unit_; }
    [[nodiscard]] bool unitKnown() const noexcept { return unitKnown_; }
    void setUnit(const QString& unit);
    [[nodiscard]] QStringList notes() const;
    [[nodiscard]] int typedOverCount() const noexcept { return static_cast<int>(typedOver_.size()); }
    [[nodiscard]] QObject* measureObject() noexcept { return &measure_; }
    [[nodiscard]] SheetMeasure& measure() noexcept { return measure_; }

    // --- for the view -------------------------------------------------------------------------
    struct View final {
        Vec centre;
        double scale{}; // pixels per drawing unit; 0: show all of it
    };
    [[nodiscard]] std::shared_ptr<const PageScene> current() const { return current_; }
    [[nodiscard]] const loupe::sheet::Shown& shown() const noexcept { return shown_; }
    [[nodiscard]] View view() const;
    void setView(const View& view);

    // The next dimension that was typed over, for the view to go to.
    Q_INVOKABLE void showNextTypedOver();

    [[nodiscard]] QVariantMap state() const;
    void restoreState(const QVariantMap& state);

signals:
    void opened();
    void failed(const QString& message);
    void loadingChanged();
    void pagesChanged();
    void pageChanged();
    void unitChanged();
    void unitChosen(const QString& unit);
    void scaleChanged();
    void editsChanged();
    void exportingChanged();
    void exported(bool ok, const QString& message, const QUrl& file);
    void shownChanged();
    void goTo(double x, double y, double width, double height);

private:
    friend class SheetLayers;
    struct Loaded;
    void finished(const std::shared_ptr<Loaded>& loaded);
    void usePage(int page, std::shared_ptr<PageScene> scene);
    void applyScales();
    void showLayers();
    void setDecimals();
    [[nodiscard]] SheetPrint print(int page, const std::shared_ptr<const PageScene>& scene) const;
    void run(const QUrl& to, std::function<QString()> work);

    std::shared_ptr<const Document> document_;
    std::shared_ptr<const PageScene> current_;
    std::map<int, std::shared_ptr<PageScene>> scenes_;
    std::map<int, View> views_;
    SheetLayers layers_{*this};
    loupe::sheet::Shown shown_;
    loupe::sheet::LayerEdits layersDrawn_; // as `current_` has them
    SheetMeasure measure_;
    SheetEdit edit_;
    std::map<int, double> scales_; // set by the user
    QJsonObject pendingEdits_;
    QString path_;
    bool exporting_{false};
    QVariantMap pendingState_;
    std::vector<std::uint32_t> typedOver_; // entities
    std::size_t nextTypedOver_{};
    QString unit_{QStringLiteral("mm")};
    double millimetres_{1};
    bool unitKnown_{true};
    bool fromDwg_{false};
    bool loading_{false};
    int page_{0};
    int generation_{0};
    std::shared_ptr<std::atomic_bool> cancelled_;
};

} // namespace loupe::app::sheet
