#include "OutputArrangement.h"

#ifdef HOLONIGHT_COMPOSITOR_WAYLAND
#include "qwayland-holonight-output-layout-v1.h"

#include <QGuiApplication>
#include <QWaylandClientExtensionTemplate>

#include <array>
#include <span>

namespace {
class Arrangement final : public OutputArrangement {
  class Protocol final : public QWaylandClientExtensionTemplate<Protocol>,
                         public QtWayland::holonight_output_layout_v1 {
   public:
    explicit Protocol(Arrangement& owner) : QWaylandClientExtensionTemplate(4), owner_(owner) {
      connect(this, &QWaylandClientExtension::activeChanged, this, [this] {
        if (!isActive()) {
          pending_.clear();
          owner_.current_ = {};
          emit owner_.changed();
          while (!owner_.replies_.isEmpty()) {
            owner_.replies_.takeFirst()({});
          }
        }
      });
      initialize();
    }
    Q_DISABLE_COPY_MOVE(Protocol)
    ~Protocol() override {
      if (isInitialized()) {
        destroy();
      }
    }

   private:
    void holonight_output_layout_v1_output(const QString& connector, const QString& description, int32_t left,
                                           int32_t top, int32_t width, int32_t height) override {
      pending_.append({.connector = connector, .description = description, .geometry = {left, top, width, height}});
    }
    void holonight_output_layout_v1_mode(uint32_t mode_id, int32_t width, int32_t height, int32_t refresh,
                                         uint32_t preferred) override {
      pending_.last().modes.append(
          {.id = mode_id, .pixels = {width, height}, .refreshMilliHz = refresh, .preferred = preferred != 0});
    }
    void holonight_output_layout_v1_configuration(const QString& identity, uint32_t mode_id, int32_t width,
                                                  int32_t height, int32_t refresh, const QString& scale,
                                                  uint32_t transform) override {
      auto& output = pending_.last();
      output.identity = identity;
      output.currentMode = {.id = mode_id, .pixels = {width, height}, .refreshMilliHz = refresh};
      for (const auto& mode : std::as_const(output.modes)) {
        if (mode.id == mode_id) {
          output.currentMode.preferred = mode.preferred;
        }
      }
      output.scale = scale.toFloat();
      output.transform = transform;
    }
    void holonight_output_layout_v1_enablement(uint32_t enabled) override { pending_.last().enabled = enabled != 0; }
    void holonight_output_layout_v1_ownership(uint32_t owned) override { owned_ = owned != 0; }
    bool owned_ = false;
    void holonight_output_layout_v1_done(uint32_t generation, uint32_t busy) override {
      owner_.current_ = {
          .generation = generation,
          .busy = busy != 0,
          .outputs = std::exchange(pending_, {}),
          .supportsConfiguration = QWaylandClientExtension::version() >= 3,
          .ownsPreview = std::exchange(owned_, false),
          .supportsEnablement = QWaylandClientExtension::version() >= 4,
      };
      emit owner_.changed();
    }
    void holonight_output_layout_v1_result(uint32_t status) override {
      emit owner_.result(static_cast<Result>(status));
    }
    void holonight_output_layout_v1_pointer_output(const QString& connector) override {
      if (!owner_.replies_.isEmpty()) {
        owner_.replies_.takeFirst()(connector);
      }
    }
    Arrangement& owner_;
    QList<DesktopOutput> pending_;
  };

 public:
  explicit Arrangement(QObject* parent) : OutputArrangement(parent) {}
  [[nodiscard]] bool available() const override { return current_.generation != 0; }
  [[nodiscard]] OutputSnapshot snapshot() const override { return current_; }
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
    for (const auto& position : positions) {
      const std::array coordinates{position.x(), position.y()};
      data.append(QByteArrayView(std::as_bytes(std::span{coordinates})));
    }
    protocol_.preview(generation, data);
  }
  void previewConfiguration(quint32 generation, const QList<OutputConfiguration>& outputs) override {
    if (!current_.supportsConfiguration || generation != current_.generation ||
        outputs.size() != current_.outputs.size()) {
      emit result(Result::Rejected);
      return;
    }
    QByteArray data;
    for (const auto& output : outputs) {
      if (!current_.supportsEnablement && !output.enabled) {
        emit result(Result::Rejected);
        return;
      }
      const std::array<qint32, 5> fields{
          output.position.x(), output.position.y(),    static_cast<qint32>(output.modeId),
          output.scale120,     output.enabled ? 1 : 0,
      };
      const auto values = std::span{fields}.first(current_.supportsEnablement ? 5 : 4);
      data.append(QByteArrayView(std::as_bytes(values)));
    }
    if (current_.supportsEnablement) {
      protocol_.configure_outputs(generation, data);
    } else {
      protocol_.configure(generation, data);
    }
  }
  void confirm(quint32 generation) override {
    if (available()) {
      protocol_.confirm(generation);
    } else {
      emit result(Result::Rejected);
    }
  }
  void revert(quint32 generation) override {
    if (available()) {
      protocol_.revert(generation);
    } else {
      emit result(Result::Rejected);
    }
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
  if (QGuiApplication::platformName().startsWith(QStringLiteral("wayland"))) {
    return new Arrangement(parent);
  }
#else
  Q_UNUSED(parent)
#endif
  return nullptr;
}
