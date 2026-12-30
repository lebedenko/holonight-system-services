#include "SwayBackend.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <chrono>
#include <limits>
#include <utility>

using namespace std::chrono_literals;

SwayBackend::SwayBackend(QString socket_path, QObject* parent)
    : CompositorBackend(parent),
      socket_path_(socket_path.isEmpty() ? qEnvironmentVariable("SWAYSOCK") : std::move(socket_path)) {
  refresh_timer_.setSingleShot(true);
  reconnect_timer_.setSingleShot(true);
  connect(&refresh_timer_, &QTimer::timeout, this, &SwayBackend::beginRefresh);
  connect(&reconnect_timer_, &QTimer::timeout, this, &SwayBackend::connectSockets);
  connect(&request_socket_, &QLocalSocket::readyRead, this, &SwayBackend::handleRequestData);
  connect(&subscription_socket_, &QLocalSocket::readyRead, this, &SwayBackend::handleSubscriptionData);
  for (auto* socket : {&request_socket_, &subscription_socket_}) {
    connect(socket, &QLocalSocket::connected, this, &SwayBackend::subscribeWhenConnected);
    connect(socket, &QLocalSocket::disconnected, this,
            [this] { disconnectSession(QStringLiteral("Sway IPC disconnected")); });
    connect(socket, &QLocalSocket::errorOccurred, this,
            [this] { disconnectSession(QStringLiteral("Sway IPC socket error")); });
  }
  for (auto* deadline : {&connection_deadline_, &subscription_deadline_, &response_deadline_}) {
    deadline->setSingleShot(true);
    deadline->setTimerType(Qt::PreciseTimer);
  }
  connect(&connection_deadline_, &QTimer::timeout, this,
          [this] { disconnectSession(QStringLiteral("Sway IPC connection timed out")); });
  connect(&subscription_deadline_, &QTimer::timeout, this,
          [this] { disconnectSession(QStringLiteral("Sway IPC subscription timed out")); });
  connect(&response_deadline_, &QTimer::timeout, this,
          [this] { disconnectSession(QStringLiteral("Sway IPC response timed out")); });
}

SwayBackend::~SwayBackend() {
  request_socket_.disconnect(this);
  subscription_socket_.disconnect(this);
}

void SwayBackend::start() {
  if (socket_path_.isEmpty()) {
    fail(QStringLiteral("SWAYSOCK is not set"));
    return;
  }
  connectSockets();
}

void SwayBackend::connectSockets() {
  if (session_active_ || reconnect_timer_.isActive()) {
    return;
  }
  session_active_ = true;
  connection_deadline_.start(3s);
  request_socket_.connectToServer(socket_path_, QIODevice::ReadWrite);
  if (session_active_) {
    subscription_socket_.connectToServer(socket_path_, QIODevice::ReadWrite);
  }
}

void SwayBackend::subscribeWhenConnected() {
  if (!session_active_ || request_socket_.state() != QLocalSocket::ConnectedState ||
      subscription_socket_.state() != QLocalSocket::ConnectedState) {
    return;
  }
  connection_deadline_.stop();
  subscription_deadline_.start(3s);
  const auto frame = encodeSwayIpcFrame(kSubscribe, QByteArrayLiteral(R"(["workspace","window","output","shutdown"])"));
  if (subscription_socket_.write(frame) != frame.size()) {
    disconnectSession(QStringLiteral("Sway IPC subscription transport failed"));
  }
}

void SwayBackend::activateWorkspace(const QString& workspace_id) {
  if (workspace_names_.contains(workspace_id)) {
    dispatchActivation({.id = workspace_id});
  }
}
void SwayBackend::activateNumberedSlot(int slot) {
  if (slot > 0) {
    dispatchActivation({.slot = slot});
  }
}
void SwayBackend::dispatchActivation(const WorkspaceActivation& activation) {
  if (!subscription_ready_) {
    return;
  }
  if (phase_ != RequestPhase::Idle) {
    pending_activation_ = activation;
    return;
  }
  if (activation.slot == 0 && !workspace_names_.contains(activation.id)) {
    drainWork();
    return;
  }
  const QString command =
      activation.slot > 0 ? QStringLiteral("workspace --no-auto-back-and-forth number %1").arg(activation.slot)
                          : QStringLiteral("workspace --no-auto-back-and-forth \"") +
                                escapeSwayWorkspaceName(workspace_names_.value(activation.id)) + QStringLiteral("\"");
  phase_ = RequestPhase::WorkspaceActivation;
  if (!sendRequest(kCommand, command.toUtf8())) {
    disconnectSession(QStringLiteral("Sway workspace activation transport failed"));
  }
}

bool SwayBackend::sendRequest(quint32 type, const QByteArray& payload) {
  const QByteArray frame = encodeSwayIpcFrame(type, payload);
  response_deadline_.start(3s);
  return request_socket_.write(frame) == frame.size() && session_active_;
}

void SwayBackend::scheduleRefresh() {
  if (phase_ != RequestPhase::Idle) {
    refresh_dirty_ = true;
    return;
  }
  if (!refresh_timer_.isActive()) {
    refresh_timer_.start(0);
  }
}

void SwayBackend::beginRefresh() {
  if (request_socket_.state() != QLocalSocket::ConnectedState || phase_ != RequestPhase::Idle) {
    return;
  }
  refresh_dirty_ = false;
  workspaces_.clear();
  outputs_.clear();
  phase_ = RequestPhase::Workspaces;
  if (!sendRequest(kGetWorkspaces)) {
    disconnectSession(QStringLiteral("Sway refresh transport failed"));
  }
}

void SwayBackend::handleRequestData() {
  if (!session_active_) {
    return;
  }
  if (!request_decoder_.append(request_socket_.readAll())) {
    disconnectSession(request_decoder_.error());
    return;
  }
  for (const SwayIpcFrame& frame : request_decoder_.takeFrames()) {
    if (!handleRequestFrame(frame)) {
      return;
    }
  }
}

quint32 SwayBackend::expectedResponseType() const {
  switch (phase_) {
    case RequestPhase::Workspaces:
      return kGetWorkspaces;
    case RequestPhase::Outputs:
      return kGetOutputs;
    case RequestPhase::Tree:
      return kGetTree;
    case RequestPhase::WorkspaceActivation:
    case RequestPhase::WindowActivation:
      return kCommand;
    case RequestPhase::Idle:
      return std::numeric_limits<quint32>::max();
  }
  return std::numeric_limits<quint32>::max();
}

bool SwayBackend::handleRequestFrame(const SwayIpcFrame& frame) {
  if (frame.type != expectedResponseType()) {
    disconnectSession(QStringLiteral("unexpected Sway IPC response type"));
    return false;
  }
  response_deadline_.stop();
  switch (phase_) {
    case RequestPhase::Workspaces:
      workspaces_ = frame.payload;
      phase_ = RequestPhase::Outputs;
      if (!sendRequest(kGetOutputs)) {
        disconnectSession(QStringLiteral("Sway refresh transport failed"));
        return false;
      }
      break;
    case RequestPhase::Outputs:
      outputs_ = frame.payload;
      phase_ = RequestPhase::Tree;
      if (!sendRequest(kGetTree)) {
        disconnectSession(QStringLiteral("Sway refresh transport failed"));
        return false;
      }
      break;
    case RequestPhase::Tree:
      finishRefresh(frame.payload);
      break;
    case RequestPhase::WorkspaceActivation:
    case RequestPhase::WindowActivation:
      finishActivation(frame.payload, phase_);
      break;
    case RequestPhase::Idle:
      return false;
  }
  return true;
}

void SwayBackend::finishRefresh(const QByteArray& tree) {
  phase_ = RequestPhase::Idle;
  if (auto refresh = parseSwayRefresh(workspaces_, outputs_, tree)) {
    snapshot_ready_ = true;
    reconnect_delay_ms_ = 1000;
    numbered_ = refresh->numbered;
    workspace_names_ = refresh->names;
    activation_candidates_.clear();
    activation_container_ids_.clear();
    for (const SwayWindowInfo& window : refresh->windows) {
      activation_candidates_.append(window.candidate);
      activation_container_ids_.append(window.container_id);
    }
    window_ids_.clear();
    for (const auto& window : refresh->snapshot.windows) {
      window_ids_.insert(window.id);
    }
    refresh->snapshot.capabilities.window_activation = true;
    emit snapshotReady(std::move(refresh->snapshot));
  } else {
    disconnectSession(QStringLiteral("invalid Sway refresh response"));
    return;
  }
  drainWork();
}

void SwayBackend::finishActivation(const QByteArray& payload, RequestPhase completed_phase) {
  phase_ = RequestPhase::Idle;
  const QJsonDocument response = QJsonDocument::fromJson(payload);
  if (!response.isArray() || response.array().isEmpty() ||
      !response.array().first().toObject().value(QStringLiteral("success")).toBool(false)) {
    fail(completed_phase == RequestPhase::WindowActivation ? QStringLiteral("Sway window activation rejected")
                                                           : QStringLiteral("Sway workspace activation failed"));
  }
  refresh_dirty_ = true;
  drainWork();
}

WindowActivationResult SwayBackend::requestWindowActivation(const WindowActivationRequest& request) {
  if (!isValidWindowActivationRequest(request)) {
    return WindowActivationResult::InvalidRequest;
  }
  if (!snapshot_ready_) {
    return WindowActivationResult::Disconnected;
  }
  const WindowActivationResolution resolution = resolveWindowActivation(request, activation_candidates_);
  if (resolution.result != WindowActivationResult::Accepted) {
    return resolution.result;
  }
  const quint64 container_id = activation_container_ids_.at(*resolution.candidate_index);
  switch (activateWindow(container_id, false)) {
    case WindowCommandResult::Accepted:
      return WindowActivationResult::Accepted;
    case WindowCommandResult::Busy:
      return WindowActivationResult::Busy;
    default:
      return WindowActivationResult::Failed;
  }
}

WindowCommandResult SwayBackend::requestWindowCommand(const QString& identifier, WindowCommand command) {
  if (command != WindowCommand::Activate) {
    return WindowCommandResult::Unsupported;
  }
  if (!window_ids_.contains(identifier)) {
    return WindowCommandResult::InvalidWindow;
  }
  return activateWindow(identifier.toULongLong(), true);
}

WindowCommandResult SwayBackend::activateWindow(quint64 container_id, bool revalidate) {
  if (phase_ != RequestPhase::Idle) {
    if (pending_window_container_id_) {
      return WindowCommandResult::Busy;
    }
    pending_window_container_id_ = PendingWindow{.id = container_id, .revalidate = revalidate};
    return WindowCommandResult::Accepted;
  }
  if (!beginWindowActivation(container_id)) {
    disconnectSession(QStringLiteral("Sway window activation transport failed"));
    return WindowCommandResult::Failed;
  }
  return WindowCommandResult::Accepted;
}

bool SwayBackend::beginWindowActivation(quint64 container_id) {
  phase_ = RequestPhase::WindowActivation;
  const QByteArray command =
      QByteArrayLiteral("[con_id=") + QByteArray::number(container_id) + QByteArrayLiteral("] focus");
  if (sendRequest(kCommand, command)) {
    return true;
  }
  return false;
}

void SwayBackend::drainWork() {
  if (phase_ != RequestPhase::Idle) {
    return;
  }
  if (pending_window_container_id_) {
    const auto target = std::exchange(pending_window_container_id_, std::nullopt).value();
    if ((!target.revalidate || window_ids_.contains(QString::number(target.id))) && !beginWindowActivation(target.id)) {
      disconnectSession(QStringLiteral("Sway window activation transport failed"));
      return;
    }
    if (phase_ != RequestPhase::Idle) {
      return;
    }
  }
  if (pending_activation_) {
    const auto activation = std::exchange(pending_activation_, std::nullopt).value();
    dispatchActivation(activation);
    return;
  }
  if (refresh_dirty_) {
    scheduleRefresh();
  }
}

void SwayBackend::handleSubscriptionData() {
  if (!session_active_) {
    return;
  }
  if (!subscription_decoder_.append(subscription_socket_.readAll())) {
    disconnectSession(subscription_decoder_.error());
    return;
  }
  for (const SwayIpcFrame& frame : subscription_decoder_.takeFrames()) {
    if (!subscription_ready_) {
      const QJsonDocument response = QJsonDocument::fromJson(frame.payload);
      if (frame.type != kSubscribe || !response.isObject() ||
          !response.object().value(QStringLiteral("success")).toBool(false)) {
        disconnectSession(QStringLiteral("Sway IPC subscription rejected"));
        return;
      }
      subscription_deadline_.stop();
      subscription_ready_ = true;
      scheduleRefresh();
      continue;
    }
    if ((frame.type & kEventBit) == 0) {
      disconnectSession(QStringLiteral("non-event traffic on Sway subscription socket"));
      return;
    }
    scheduleRefresh();
  }
}

void SwayBackend::fail(const QString& diagnostic) {
  snapshot_ready_ = false;
  activation_candidates_.clear();
  activation_container_ids_.clear();
  numbered_ = {};
  workspace_names_.clear();
  window_ids_.clear();
  emit snapshotReady({.connected = false, .diagnostic = diagnostic});
}

void SwayBackend::disconnectSession(const QString& diagnostic) {
  if (!session_active_) {
    return;
  }
  session_active_ = false;
  subscription_ready_ = false;
  connection_deadline_.stop();
  subscription_deadline_.stop();
  response_deadline_.stop();
  refresh_timer_.stop();
  request_decoder_ = {};
  subscription_decoder_ = {};
  phase_ = RequestPhase::Idle;
  workspaces_.clear();
  outputs_.clear();
  pending_window_container_id_.reset();
  pending_activation_.reset();
  refresh_dirty_ = false;
  request_socket_.abort();
  subscription_socket_.abort();
  scheduleReconnect();
  fail(diagnostic);
}

void SwayBackend::scheduleReconnect() {
  if (reconnect_timer_.isActive()) {
    return;
  }
  reconnect_timer_.start(reconnect_delay_ms_);
  reconnect_delay_ms_ = std::min(reconnect_delay_ms_ * 2, 30000);
}
