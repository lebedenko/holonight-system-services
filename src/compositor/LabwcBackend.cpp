#include "LabwcBackend.h"

#include "ForeignToplevelState.h"
#include "LabwcMembership.h"
#include "qwayland-holonight-workspace-membership-v1.h"

#include <QGuiApplication>
#include <QScreen>
#include <QUuid>
#include <QtGui/qguiapplication_platform.h>

#include <algorithm>
#include <cstring>
#include <span>
#include <wayland-client.h>

class LabwcMembership final : public QWaylandClientExtensionTemplate<LabwcMembership>,
                              public QtWayland::holonight_workspace_membership_v1 {
 public:
  explicit LabwcMembership(int version) : QWaylandClientExtensionTemplate(version) {}
  Q_DISABLE_COPY_MOVE(LabwcMembership)
  ~LabwcMembership() override {
    if (isInitialized()) {
      destroy();
    }
  }
  void start() { initialize(); }
};

class LabwcObservation final : public QtWayland::holonight_workspace_observation_v1 {
 public:
  LabwcObservation(struct ::holonight_workspace_observation_v1* object, LabwcBackend* backend)
      : QtWayland::holonight_workspace_observation_v1(object), backend_(backend) {}
  Q_DISABLE_COPY_MOVE(LabwcObservation)
  ~LabwcObservation() override {
    if (isInitialized()) {
      destroy();
    }
  }
  [[nodiscard]] const LabwcAssignment& assignment() const { return assignment_; }

 private:
  LabwcAssignment assignment_;
  void holonight_workspace_observation_v1_assignment(const QString& workspace, uint32_t pinned) override {
    assignment_.assign(workspace, pinned);
  }
  void holonight_workspace_observation_v1_capture_identifier(const QString& identifier) override {
    assignment_.setCapture(identifier);
  }
  void holonight_workspace_observation_v1_done() override {
    assignment_.commit();
    backend_->schedulePublish();
  }
  void holonight_workspace_observation_v1_move_rejected(uint32_t serial) override {
    emit backend_->moveEvents.rejected(serial);
  }
  void holonight_workspace_observation_v1_placed(uint32_t serial) override {
    emit backend_->placementEvents.finished(serial, true);
  }
  void holonight_workspace_observation_v1_placement_rejected(uint32_t serial) override {
    emit backend_->placementEvents.finished(serial, false);
  }
  void holonight_workspace_observation_v1_closed() override {
    assignment_ = {};
    destroy();
    backend_->schedulePublish();
  }
  LabwcBackend* backend_;
};

class LabwcWindow final : public QtWayland::zwlr_foreign_toplevel_handle_v1 {
 public:
  [[nodiscard]] QList<WindowCommand> operations() const {
    return foreignToplevelOperations(static_cast<int>(version()));
  }
  LabwcWindow(struct ::zwlr_foreign_toplevel_handle_v1* handle, LabwcBackend* backend)
      : QtWayland::zwlr_foreign_toplevel_handle_v1(handle), backend_(backend) {
    observe();
  }
  void observe() {
    observation_.reset();
    if (backend_->membership_->isActive()) {
      observation_ = std::make_unique<LabwcObservation>(backend_->membership_->observe(object()), backend_);
    }
  }
  LabwcWindow(const LabwcWindow&) = delete;
  LabwcWindow& operator=(const LabwcWindow&) = delete;
  LabwcWindow(LabwcWindow&&) = delete;
  LabwcWindow& operator=(LabwcWindow&&) = delete;
  ~LabwcWindow() override {
    if (isInitialized()) {
      destroy();
    }
  }

 protected:
  void zwlr_foreign_toplevel_handle_v1_title(const QString& title) override { state_.pending.window.title = title; }
  void zwlr_foreign_toplevel_handle_v1_app_id(const QString& identifier) override {
    state_.pending.window.app_id = identifier;
  }
  void zwlr_foreign_toplevel_handle_v1_output_enter(wl_output* output) override {
    state_.pending.outputs.insert(output);
  }
  void zwlr_foreign_toplevel_handle_v1_output_leave(wl_output* output) override {
    state_.pending.outputs.remove(output);
  }
  void zwlr_foreign_toplevel_handle_v1_state(wl_array* states) override {
    bool activated = false;
    state_.pending.minimized = false;
    state_.pending.maximized = false;
    state_.pending.fullscreen = false;
    const std::span bytes(static_cast<const char*>(states->data), states->size);
    for (size_t i = 0; i + sizeof(uint32_t) <= states->size; i += sizeof(uint32_t)) {
      uint32_t protocol_state{};
      std::memcpy(&protocol_state, bytes.subspan(i, sizeof(protocol_state)).data(), sizeof(protocol_state));
      activated |= protocol_state == state_activated;
      state_.pending.minimized |= protocol_state == state_minimized;
      state_.pending.maximized |= protocol_state == state_maximized;
      state_.pending.fullscreen |= protocol_state == state_fullscreen;
    }
    state_.setActivated(activated, backend_->activation_order_);
  }
  // Parent relationships do not establish authoritative workspace membership or geometry.
  void zwlr_foreign_toplevel_handle_v1_parent(
      [[maybe_unused]] struct ::zwlr_foreign_toplevel_handle_v1* parent) override {}
  void zwlr_foreign_toplevel_handle_v1_done() override {
    state_.commit();
    backend_->schedulePublish();
  }
  void zwlr_foreign_toplevel_handle_v1_closed() override {
    backend_->windows_.removeOne(this);
    backend_->schedulePublish();
    delete this;
  }

 private:
  friend class LabwcBackend;
  friend class LabwcLayout;
  std::unique_ptr<LabwcObservation> observation_;
  ForeignToplevelState state_;
  QString identifier_{QUuid::createUuid().toString(QUuid::WithoutBraces)};
  LabwcBackend* backend_;
};

class LabwcLayout final : public QtWayland::holonight_workspace_layout_v1 {
 public:
  explicit LabwcLayout(LabwcBackend& backend)
      : QtWayland::holonight_workspace_layout_v1(backend.membership_->subscribe_layout()), backend_(&backend) {}
  Q_DISABLE_COPY_MOVE(LabwcLayout)
  ~LabwcLayout() override { destroy(); }

  // A restore layout can finish before the foreign toplevel commits its
  // unminimized state. Always filter the latest complete batch, never the
  // previously filtered result. Unsubscribing discards the batch.
  void revalidate() { backend_->commitLayout(latest_, latest_capabilities_); }

 private:
  void holonight_workspace_layout_v1_output(int32_t left, int32_t top, int32_t width, int32_t height) override {
    if (width > 0 && height > 0) {
      pending_.outputs.append(QRectF(left, top, width, height));
    }
  }
  void holonight_workspace_layout_v1_window(struct ::holonight_workspace_observation_v1* observation,
                                            const QString& workspace, int32_t left, int32_t top, int32_t width,
                                            int32_t height) override {
    last_window_.clear();
    if (observation == nullptr || workspace.isEmpty() || width <= 0 || height <= 0) {
      return;
    }
    for (const auto* window : std::as_const(backend_->windows_)) {
      const auto& obs = window->observation_;
      if (obs && obs->isInitialized() && obs->object() == observation) {
        last_window_ = window->identifier_;
        pending_.windows.append({
            .window_id = window->identifier_,
            .workspace_id = QStringLiteral("protocol:") + workspace,
            .rect = QRectF(left, top, width, height),
        });
        return;
      }
    }
  }
  void holonight_workspace_layout_v1_output_details(uint32_t output_id, uint32_t topology, int32_t left, int32_t top,
                                                    int32_t width, int32_t height) override {
    capabilities_.topology = topology;
    capabilities_.outputs.append({.id = output_id, .usable = QRectF(left, top, width, height)});
  }
  void holonight_workspace_layout_v1_placement_policy(uint32_t mode) override {
    if (!last_window_.isEmpty() && mode <= static_cast<quint32>(PlacementPolicy::Tiled)) {
      capabilities_.policies.insert(last_window_, static_cast<PlacementPolicy>(mode));
    }
  }
  void holonight_workspace_layout_v1_tile_target(uint32_t output, int32_t left, int32_t top, int32_t width,
                                                 int32_t height) override {
    if (capabilities_.policies.value(last_window_) == PlacementPolicy::Tiled && width > 0 && height > 0) {
      capabilities_.tile_targets[last_window_].insert(output, QRectF(left, top, width, height));
    }
  }
  void holonight_workspace_layout_v1_done() override {
    latest_ = std::exchange(pending_, {});
    latest_capabilities_ = std::exchange(capabilities_, {});
    revalidate();
  }
  QString last_window_;
  PlacementCapabilities capabilities_;
  LabwcBackend* backend_;
  WorkspaceLayout pending_;
  WorkspaceLayout latest_;
  PlacementCapabilities latest_capabilities_;
};

void LabwcBackend::setLayoutSubscribed(bool subscribed) {
  layout_requested_ = subscribed;
  reconcileLayout();
}

void LabwcBackend::reconcileLayout() {
  if (!layout_requested_ || !available_ || !workspace_snapshot_.connected || !membership_ || !membership_->isActive() ||
      membership_->QWaylandClientExtension::version() < 4) {
    subscription_.reset();
    commitLayout({});
  } else if (!subscription_) {
    subscription_ = std::make_unique<LabwcLayout>(*this);
  } else {
    subscription_->revalidate();
  }
}

void LabwcBackend::commitLayout(WorkspaceLayout layout, PlacementCapabilities capabilities) {
  // Revalidate both at done and on inventory changes. Objects can disappear
  // between the two independent protocol streams.
  layout.windows.removeIf([&](const WorkspacePlacement& placement) {
    return layout.outputs.isEmpty() ||
           !std::ranges::contains(workspace_snapshot_.workspaces, placement.workspace_id, &CompositorWorkspace::id) ||
           !std::ranges::any_of(windows_, [&](const LabwcWindow* window) {
             return window->identifier_ == placement.window_id && window->state_.ready &&
                    !window->state_.committed.minimized && window->observation_ &&
                    window->observation_->assignment().committed == placement.workspace_id;
           });
  });
  if (capabilities.outputs.size() != layout.outputs.size()) {
    capabilities = {};
  }
  capabilities.policies.removeIf(
      [&](auto entry) { return !std::ranges::contains(layout.windows, entry.key(), &WorkspacePlacement::window_id); });
  capabilities.tile_targets.removeIf([&](auto entry) { return !capabilities.policies.contains(entry.key()); });
  if (layout_ != layout || capabilities_ != capabilities) {
    capabilities_ = std::move(capabilities);
    layout_ = std::move(layout);
    emit layoutEvents.changed();
  }
}

class LabwcProtocol final : public QWaylandClientExtensionTemplate<LabwcProtocol>,
                            public QtWayland::zwlr_foreign_toplevel_manager_v1 {
 public:
  explicit LabwcProtocol(LabwcBackend* backend)
      : QWaylandClientExtensionTemplate(backend->maximum_protocol_version_), backend_(backend) {}
  void bind() { initialize(); }
  LabwcProtocol(const LabwcProtocol&) = delete;
  LabwcProtocol& operator=(const LabwcProtocol&) = delete;
  LabwcProtocol(LabwcProtocol&&) = delete;
  LabwcProtocol& operator=(LabwcProtocol&&) = delete;
  // The foreign manager has no enumeration-done event. Fence its initial
  // announcements before an empty inventory can imply empty workspaces.
  void beginEnumeration() {
    static constexpr wl_callback_listener listener{
        .done =
            [](void* data, wl_callback* callback, uint32_t) {
              auto* self = static_cast<LabwcProtocol*>(data);
              wl_callback_destroy(callback);
              self->enumeration_ = nullptr;
              self->enumerated_ = true;
              self->backend_->schedulePublish();
            },
    };
    enumerated_ = false;
    if (enumeration_ != nullptr) {
      wl_callback_destroy(enumeration_);
    }
    auto* native = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    enumeration_ = wl_display_sync(native->display());
    if (enumeration_ != nullptr) {
      wl_callback_add_listener(enumeration_, &listener, this);
    }
  }
  [[nodiscard]] bool enumerated() const { return enumerated_; }
  ~LabwcProtocol() override {
    if (enumeration_ != nullptr) {
      wl_callback_destroy(enumeration_);
    }
    if (isInitialized()) {
      if (isActive() && !finished_) {
        stop();
      }
      ::zwlr_foreign_toplevel_manager_v1_destroy(object());
    }
  }

 protected:
  void zwlr_foreign_toplevel_manager_v1_toplevel(struct ::zwlr_foreign_toplevel_handle_v1* handle) override {
    backend_->windows_.append(new LabwcWindow(handle, backend_));
  }
  void zwlr_foreign_toplevel_manager_v1_finished() override {
    finished_ = true;
    backend_->protocolFinished();
  }

 private:
  LabwcBackend* backend_;
  wl_callback* enumeration_{nullptr};
  bool enumerated_{false};
  bool finished_{false};
};

LabwcBackend::LabwcBackend(QObject* parent, int maximum_protocol_version, int membership_version)
    : CompositorBackend(parent),
      maximum_protocol_version_(std::clamp(maximum_protocol_version, 1, 3)),
      membership_version_(std::clamp(membership_version, 1, 5)) {
  connect(&workspace_, &CompositorBackend::snapshotReady, this, [this](CompositorSnapshot snapshot) {
    workspace_snapshot_ = std::move(snapshot);
    schedulePublish();
  });
  reconnect_timer_.setSingleShot(true);
  reconnect_timer_.setInterval(1000);
  connect(&reconnect_timer_, &QTimer::timeout, this, &LabwcBackend::connectProtocol);
  connect(qGuiApp, &QGuiApplication::screenAdded, this, [this](QScreen*) { schedulePublish(); });
  connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this](QScreen*) { schedulePublish(); });
}
LabwcBackend::~LabwcBackend() { qDeleteAll(windows_); }
void LabwcBackend::start() {
  if (!membership_) {
    membership_ = std::make_unique<LabwcMembership>(membership_version_);
    connect(membership_.get(), &QWaylandClientExtension::activeChanged, this, [this] {
      for (auto* window : std::as_const(windows_)) {
        window->observe();
      }
      if (!membership_->isActive() && membership_->isInitialized()) {
        reconcileLayout();
        membership_->destroy();
      }
      schedulePublish();
    });
    membership_->start();
  }
  workspace_.start();
  if (!protocol_) {
    connectProtocol();
  }
}
bool LabwcBackend::workspaceMovesAvailable() const {
  return available_ && workspace_snapshot_.connected && membership_ && membership_->isActive() &&
         membership_->QWaylandClientExtension::version() >= 3;
}

quint32 LabwcBackend::requestWorkspaceMove(const QString& window, const QString& source, const QString& destination) {
  const auto prefix = QStringLiteral("protocol:");
  const auto known = [&](const QString& identifier) {
    return identifier.startsWith(prefix) && identifier.size() > prefix.size() &&
           std::ranges::contains(workspace_snapshot_.workspaces, identifier, &CompositorWorkspace::id);
  };
  if (!workspaceMovesAvailable() || source == destination || !known(source) || !known(destination)) {
    return 0;
  }
  for (auto* candidate : std::as_const(windows_)) {
    auto* observation = candidate->observation_.get();
    if (candidate->identifier_ == window && candidate->state_.ready && observation != nullptr &&
        observation->isInitialized() && observation->assignment().committed == source) {
      if (++move_serial_ == 0) {
        ++move_serial_;
      }
      observation->move_to_workspace(source.mid(prefix.size()), destination.mid(prefix.size()), move_serial_);
      return move_serial_;
    }
  }
  return 0;
}

quint32 LabwcBackend::requestPlacement(const QString& window, const QString& source, const QString& destination,
                                       quint32 output, quint32 topology, QPoint position) {
  const auto prefix = QStringLiteral("protocol:");
  const auto known = [&](const QString& identifier) {
    return identifier.startsWith(prefix) && identifier.size() > prefix.size() &&
           std::ranges::contains(workspace_snapshot_.workspaces, identifier, &CompositorWorkspace::id);
  };
  if (!workspaceMovesAvailable() || topology == 0 || topology != capabilities_.topology ||
      capabilities_.policies.value(window) == PlacementPolicy::Fixed ||
      !std::ranges::contains(capabilities_.outputs, output, &PlacementOutput::id) || !known(source) ||
      !known(destination)) {
    return 0;
  }
  for (auto* candidate : std::as_const(windows_)) {
    auto* observation = candidate->observation_.get();
    if (candidate->identifier_ == window && candidate->state_.ready && observation != nullptr &&
        observation->isInitialized() && observation->assignment().committed == source) {
      if (++move_serial_ == 0) {
        ++move_serial_;
      }
      observation->place(source.mid(prefix.size()), destination.mid(prefix.size()), output, topology, position.x(),
                         position.y(), move_serial_);
      return move_serial_;
    }
  }
  return 0;
}

void LabwcBackend::activateWorkspace(const QString& identifier) { workspace_.activateWorkspace(identifier); }
void LabwcBackend::connectProtocol() {
  qDeleteAll(windows_);
  windows_.clear();
  protocol_.reset();
  available_ = false;
  protocol_ = std::make_unique<LabwcProtocol>(this);
  connect(protocol_.get(), &QWaylandClientExtension::activeChanged, this, [this] {
    if (!protocol_->isActive()) {
      protocolFinished();
      return;
    }
    available_ = true;
    protocol_->beginEnumeration();
    reconnect_timer_.stop();
    schedulePublish();
  });
  protocol_->bind();
  if (protocol_->isActive()) {
    available_ = true;
    schedulePublish();
  } else {
    {
      protocolFinished();
    }
  }
}
void LabwcBackend::protocolFinished() {
  available_ = false;
  reconcileLayout();
  qDeleteAll(windows_);
  windows_.clear();
  schedulePublish();
  reconnect_timer_.start();
}
void LabwcBackend::schedulePublish() {
  if (publish_pending_) {
    return;
  }
  publish_pending_ = true;
  QTimer::singleShot(0, this, [this] {
    publish_pending_ = false;
    publish();
  });
}
WindowCommandResult LabwcBackend::requestWindowCommand(const QString& identifier, WindowCommand command) {
  if (!available_) {
    return WindowCommandResult::Disconnected;
  }
  LabwcWindow* target = nullptr;
  for (auto* window : std::as_const(windows_)) {
    if (window->identifier_ == identifier && window->state_.ready) {
      target = window;
    }
  }
  if (target == nullptr) {
    return WindowCommandResult::InvalidWindow;
  }
  if (!target->operations().contains(command)) {
    return WindowCommandResult::Unsupported;
  }
  switch (command) {
    case WindowCommand::Activate: {
      auto* native = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
      auto* seat = (native != nullptr) ? native->seat() : nullptr;
      if (seat == nullptr) {
        return WindowCommandResult::MissingSeat;
      }
      target->activate(seat);
      break;
    }
    case WindowCommand::Minimize:
      target->set_minimized();
      break;
    case WindowCommand::Restore:
      target->unset_minimized();
      break;
    case WindowCommand::Maximize:
      target->set_maximized();
      break;
    case WindowCommand::Unmaximize:
      target->unset_maximized();
      break;
    case WindowCommand::Fullscreen:
      target->set_fullscreen(nullptr);
      break;
    case WindowCommand::Unfullscreen:
      target->unset_fullscreen();
      break;
    case WindowCommand::Close:
      target->close();
      break;
  }
  return WindowCommandResult::Accepted;
}
void LabwcBackend::publish() {
  QHash<QString, CompositorActiveWindow> windows;
  QList<CompositorWindow> inventory;
  QHash<wl_output*, QString> names;
  for (auto* screen : QGuiApplication::screens()) {
    auto* native = screen->nativeInterface<QNativeInterface::QWaylandScreen>();
    if (native != nullptr) {
      names.insert(native->output(), screen->name());
    }
  }
  if (available_) {
    QList<const ForeignToplevelState*> states;
    for (const auto* window : std::as_const(windows_)) {
      if (!window->state_.ready) {
        continue;
      }
      states.append(&window->state_);
      const auto& value = window->state_.committed;
      auto outputs = window->state_.onOutputs(names).keys();
      outputs.sort();
      inventory.append({
          .id = window->identifier_,
          .title = value.window.title,
          .app_id = value.window.app_id,
          .outputs = outputs,
          .activated = value.activated,
          .minimized = value.minimized,
          .maximized = value.maximized,
          .fullscreen = value.fullscreen,
          .operations = window->operations(),
          .foreign_toplevel_identifier =
              window->observation_ ? window->observation_->assignment().capture : std::nullopt,
      });
    }
    if (const auto* active = ForeignToplevelState::active(states)) {
      windows = active->onOutputs(names);
    }
  }
  auto snapshot = mergeLabwcSnapshot(workspace_snapshot_, available_, windows);
  snapshot.capabilities.window_listing = available_;
  // Foreign toplevels identify the focused output only when the active window is wholly on one output.
  if (windows.size() == 1) {
    snapshot.focused_output = windows.constBegin().key();
    snapshot.capabilities.focused_output = true;
  }
  snapshot.windows = std::move(inventory);
  if (available_ && workspace_snapshot_.connected && membership_->isActive()) {
    QHash<QString, QString> assignments;
    for (const auto* window : std::as_const(windows_)) {
      if (window->observation_ && window->observation_->assignment().committed) {
        assignments.insert(window->identifier_, *window->observation_->assignment().committed);
      }
    }
    projectLabwcMembership(snapshot, assignments,
                           protocol_->enumerated() && windows_.size() == snapshot.windows.size());
  }
  reconcileLayout();
  emit snapshotReady(snapshot);
}
