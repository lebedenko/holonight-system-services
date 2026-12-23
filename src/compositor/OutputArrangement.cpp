#include "OutputArrangement.h"

#ifdef HOLONIGHT_COMPOSITOR_WAYLAND
#include "qwayland-holonight-output-layout-v1.h"

#include <QGuiApplication>
#include <QWaylandClientExtensionTemplate>

namespace {
class Arrangement final : public OutputArrangement {
  class Protocol final : public QWaylandClientExtensionTemplate<Protocol>,
                         public QtWayland::holonight_output_layout_v1 {
   public:
    explicit Protocol(Arrangement& owner) : QWaylandClientExtensionTemplate(2), owner_(owner) {
      connect(this, &QWaylandClientExtension::activeChanged, this, [this] {
        if (!isActive()) {
          pending_.clear();
          owner_.current_ = {};
          emit owner_.changed();
          while (!owner_.replies_.isEmpty()) owner_.replies_.takeFirst()({});
        }
      });
      initialize();
    }
    ~Protocol() override {
      if (isInitialized()) destroy();
    }

   private:
    void holonight_output_layout_v1_output(const QString& connector, const QString& description, int32_t x, int32_t y,
                                           int32_t width, int32_t height) override {
      pending_.append({connector, description, {x, y, width, height}});
    }
    void holonight_output_layout_v1_done(uint32_t generation, uint32_t busy) override {
      owner_.current_ = {generation, busy != 0, std::exchange(pending_, {})};
      emit owner_.changed();
    }
    void holonight_output_layout_v1_result(uint32_t status) override {
      emit owner_.result(static_cast<Result>(status));
    }
    void holonight_output_layout_v1_pointer_output(const QString& connector) override {
      if (!owner_.replies_.isEmpty()) owner_.replies_.takeFirst()(connector);
    }
    Arrangement& owner_;
    QList<DesktopOutput> pending_;
  };

 public:
  explicit Arrangement(QObject* parent) : OutputArrangement(parent) {}
  bool available() const override { return current_.generation != 0; }
  OutputSnapshot snapshot() const override { return current_; }
  void requestPointerOutput(PointerReply reply) override {
    if (!protocol_.isActive() || protocol_.QWaylandClientExtension::version() < 2) {
      reply({});
      return;
    }
    replies_.append(std::move(reply));
    protocol_.get_pointer_output();
  }
  void preview(quint32 generation, const QList<QPoint>& positions) override {
    if (!available() || positions.size() != current_.outputs.size()) {
      emit result(Result::Rejected);
      return;
    }
    QByteArray data;
    for (const auto& p : positions) {
      const qint32 pair[]{p.x(), p.y()};
      data.append(reinterpret_cast<const char*>(pair), sizeof(pair));
    }
    protocol_.preview(generation, data);
  }
  void confirm(quint32 generation) override {
    if (available())
      protocol_.confirm(generation);
    else
      emit result(Result::Rejected);
  }
  void revert(quint32 generation) override {
    if (available())
      protocol_.revert(generation);
    else
      emit result(Result::Rejected);
  }

 private:
  QList<PointerReply> replies_;
  OutputSnapshot current_;
  Protocol protocol_{*this};
};
}  // namespace
#endif

OutputArrangement* OutputArrangement::create(QObject* parent) {
#ifdef HOLONIGHT_COMPOSITOR_WAYLAND
  if (QGuiApplication::platformName().startsWith(QStringLiteral("wayland"))) return new Arrangement(parent);
#else
  Q_UNUSED(parent)
#endif
  return nullptr;
}
