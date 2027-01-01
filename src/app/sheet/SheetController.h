#pragma once

#include "app/sheet/SheetText.h"
#include "core/sheet/SheetScene.h"

#include <QAbstractListModel>
#include <QColor>
#include <QElapsedTimer>
#include <QObject>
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

class SheetController;

// The layers with something on the page shown.
class SheetLayers final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(int hiddenCount READ hiddenCount NOTIFY changed)
public:
    enum Role { NameRole = Qt::UserRole + 1, ColorRole, ShownRole };
    explicit SheetLayers(SheetController& owner);
    [[nodiscard]] int count() const noexcept { return static_cast<int>(rows_.size()); }
    [[nodiscard]] int hiddenCount() const;
    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;
    Q_INVOKABLE void setShown(int row, bool shown);
    Q_INVOKABLE void showOnly(int row);
    Q_INVOKABLE void showAll();
    void reset();
signals:
    void changed();

private:
    void refresh();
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
    // {title, value, details: [{label, value}], hint, warning}, or empty.
    Q_PROPERTY(QVariantMap result READ result NOTIFY resultChanged)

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
    [[nodiscard]] QObject* layersObject() noexcept { return &layers_; }
    [[nodiscard]] QString unit() const { return unit_; }
    [[nodiscard]] bool unitKnown() const noexcept { return unitKnown_; }
    void setUnit(const QString& unit);
    [[nodiscard]] QStringList notes() const;
    [[nodiscard]] int typedOverCount() const noexcept { return static_cast<int>(typedOver_.size()); }
    [[nodiscard]] QVariantMap result() const { return result_; }

    // --- for the view -------------------------------------------------------------------------
    struct View final {
        Vec centre;
        double scale{}; // pixels per drawing unit; 0: show all of it
    };
    // What the pointer is over or has picked, to draw.
    struct Marks final {
        std::optional<loupe::sheet::Target> hover;
        loupe::sheet::SnapKind snap{loupe::sheet::SnapKind::None};
        std::vector<loupe::sheet::Target> picks;
        loupe::sheet::Measurement measurement;
        loupe::sheet::Region region;
    };
    [[nodiscard]] std::shared_ptr<const PageScene> current() const { return current_; }
    [[nodiscard]] const loupe::sheet::Shown& shown() const noexcept { return shown_; }
    [[nodiscard]] const Marks& marks() const noexcept { return marks_; }
    [[nodiscard]] View view() const;
    void setView(const View& view);

    void hoverAt(Vec at, double tolerance);
    void hoverNothing();
    void clickAt(Vec at, double tolerance);
    Q_INVOKABLE void clearMeasurement();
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
    void resultChanged();
    void shownChanged();
    void marksChanged();
    void goTo(double x, double y, double width, double height);

private:
    friend class SheetLayers;
    struct Loaded;
    void finished(const std::shared_ptr<Loaded>& loaded);
    void usePage(int page, std::shared_ptr<const PageScene> scene);
    [[nodiscard]] std::optional<loupe::sheet::Target> targetAt(Vec at, double tolerance, loupe::sheet::SnapKind& snapped) const;
    void updateResult();
    [[nodiscard]] QString formatted(const loupe::sheet::Value& value) const;

    std::shared_ptr<const Document> document_;
    std::shared_ptr<const PageScene> current_;
    std::map<int, std::shared_ptr<const PageScene>> scenes_;
    std::map<int, View> views_;
    SheetLayers layers_{*this};
    loupe::sheet::Shown shown_;
    Marks marks_;
    QVariantMap result_;
    QString words_; // of a text that was clicked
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
