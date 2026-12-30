#include "KeyboardLayout.h"

#ifdef HOLONIGHT_COMPOSITOR_WAYLAND
#include "qwayland-holonight-keyboard-layout-v1.h"

#include <QGuiApplication>
#include <QWaylandClientExtensionTemplate>

namespace {
class Client final : public KeyboardLayout {
  class Protocol final : public QWaylandClientExtensionTemplate<Protocol>,
                         public QtWayland::holonight_keyboard_layout_v1 {
   public:
    explicit Protocol(Client& owner) : QWaylandClientExtensionTemplate(2), owner_(owner) {
      connect(this, &QWaylandClientExtension::activeChanged, this, [this] {
        if (!isActive()) {
          owner_.current_ = {};
          emit owner_.changed();
          while (owner_.pending_ > 0) {
            --owner_.pending_;
            emit owner_.result(Result::Denied);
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
    void holonight_keyboard_layout_v1_snapshot(uint32_t generation, const QString& layouts, const QString& variants,
                                               uint32_t initial, const QString& shortcut,
                                               const QString& scope) override {
      owner_.current_ = {
          .generation = generation,
          .layouts = layouts.split(','),
          .variants = variants.split(','),
          .initial = initial,
          .shortcut = shortcut,
          .scope = scope,
      };
      emit owner_.changed();
    }
    void holonight_keyboard_layout_v1_result(uint32_t status) override {
      --owner_.pending_;
      emit owner_.result(static_cast<Result>(status));
    }
    Client& owner_;
  };

 public:
  explicit Client(QObject* parent) : KeyboardLayout(parent) {}
  [[nodiscard]] KeyboardConfiguration snapshot() const override { return current_; }
  [[nodiscard]] bool canSelect() const override {
    return current_.generation != 0 && protocol_.isActive() && protocol_.QWaylandClientExtension::version() >= 2;
  }
  void selectLayout(quint32 generation, quint32 index, const QString& name) override {
    if (!canSelect()) {
      emit result(Result::Denied);
      return;
    }
    ++pending_;
    protocol_.select_layout(generation, index, name);
  }
  void apply(const KeyboardConfiguration& config) override {
    if (!protocol_.isActive()) {
      emit result(Result::Denied);
      return;
    }
    ++pending_;
    protocol_.apply(config.generation, config.layouts.join(','), config.variants.join(','), config.initial,
                    config.shortcut, config.scope);
  }

 private:
  KeyboardConfiguration current_;
  int pending_ = 0;
  Protocol protocol_{*this};
};
}  // namespace
#endif

KeyboardLayout* KeyboardLayout::create(QObject* parent) {
#ifdef HOLONIGHT_COMPOSITOR_WAYLAND
  if (QGuiApplication::platformName().startsWith(QStringLiteral("wayland"))) {
    return new Client(parent);
  }
#else
  Q_UNUSED(parent)
#endif
  return nullptr;
}
