#include "LabwcBackend.h"

#include <QGuiApplication>
#include <QRasterWindow>
#include <QTimer>

#include <algorithm>
#include <functional>
#include <print>

namespace {
const CompositorWindow* findWindow(const CompositorSnapshot& snapshot, const QString& title) {
  const CompositorWindow* target = nullptr;
  for (const auto& candidate : snapshot.windows) {
    if (candidate.title == title) {
      target = &candidate;
    }
  }
  return target;
}
bool validateOperations(LabwcBackend& backend, const CompositorWindow& target, int version) {
  if (target.operations.contains(WindowCommand::Fullscreen) != (version >= 2)) {
    QCoreApplication::exit(3);
    return false;
  }
  if (version == 1 &&
      backend.requestWindowCommand(target.id, WindowCommand::Fullscreen) != WindowCommandResult::Unsupported) {
    QCoreApplication::exit(4);
    return false;
  }
  return true;
}
// NOLINTNEXTLINE(readability-function-cognitive-complexity)  // One transition per protocol stage.
void advanceProtocol(const CompositorSnapshot& snapshot, LabwcBackend& backend, QRasterWindow& window, int version,
                     QString& identifier, int& stage, const std::function<void(WindowCommand)>& request) {
  const auto* target = findWindow(snapshot, window.title());
  if (qEnvironmentVariableIsSet("HOLONIGHT_EXPECT_MEMBERSHIP")) {
    const bool expected = qEnvironmentVariableIntValue("HOLONIGHT_EXPECT_MEMBERSHIP") == 1;
    if (!snapshot.capabilities.workspace_listing || !snapshot.capabilities.window_listing ||
        snapshot.capabilities.window_workspace_membership != expected) {
      return;
    }
    if (expected && (target != nullptr) && !target->workspace_id) {
      return;
    }
    if ((target != nullptr) && qEnvironmentVariableIsSet("HOLONIGHT_EXPECT_CAPTURE") &&
        !target->foreign_toplevel_identifier.value_or(QString{}).isEmpty() !=
            (version > 1 && qEnvironmentVariableIntValue("HOLONIGHT_EXPECT_CAPTURE") == 1)) {
      QCoreApplication::exit(8);
      return;
    }
    for (const auto& workspace : snapshot.workspaces) {
      const bool occupied = (target != nullptr) && target->workspace_id == workspace.id;
      if (workspace.occupied != (expected ? std::optional(occupied) : std::nullopt) ||
          snapshot.capabilities.occupancy || (!expected && (target != nullptr) && target->workspace_id)) {
        QCoreApplication::exit(7);
        return;
      }
    }
  }
  const auto& workspaces = snapshot.workspaces;
  const auto active = std::ranges::find(workspaces, true, &CompositorWorkspace::active);
  const auto inactive = std::ranges::find(workspaces, false, &CompositorWorkspace::active);
  const auto move = [&](bool back) {
    if (active == workspaces.end() || inactive == workspaces.end() ||
        backend.requestWorkspaceMove(identifier, back ? inactive->id : active->id, back ? active->id : inactive->id) ==
            0) {
      QCoreApplication::exit(11);
    }
  };
  if (stage == 0 && (target != nullptr)) {
    if (qEnvironmentVariableIsSet("HOLONIGHT_EXPECT_MOVES") &&
        backend.workspaceMovesAvailable() !=
            (version >= 3 && (qEnvironmentVariableIntValue("HOLONIGHT_EXPECT_MOVES") != 0))) {
      QCoreApplication::exit(10);
      return;
    }
    identifier = target->id;
    if (!validateOperations(backend, *target, version)) {
      return;
    }
    stage = 1;
    request(WindowCommand::Minimize);
  } else if (stage == 1 && (target != nullptr) && target->minimized) {
    stage = 2;
    request(WindowCommand::Restore);
    request(WindowCommand::Activate);
  } else if (stage == 2 && (target != nullptr) && !target->minimized && target->activated) {
    stage = 3;
    request(WindowCommand::Maximize);
  } else if (stage == 3 && (target != nullptr) && target->maximized) {
    if (backend.workspaceMovesAvailable()) {
      stage = 8;
      move(false);
    } else {
      stage = 4;
      request(WindowCommand::Unmaximize);
    }
  } else if (stage == 8 && (target != nullptr) && target->maximized && inactive != workspaces.end() &&
             target->workspace_id == inactive->id) {
    stage = 9;
    move(true);
  } else if (stage == 9 && (target != nullptr) && target->maximized && active != workspaces.end() &&
             target->workspace_id == active->id) {
    stage = 4;
    request(WindowCommand::Unmaximize);
  } else if (stage == 4 && (target != nullptr) && !target->maximized) {
    if (version >= 2) {
      stage = 5;
      request(WindowCommand::Fullscreen);
    } else {
      stage = 7;
      request(WindowCommand::Close);
    }
  } else if (stage == 5 && (target != nullptr) && target->fullscreen) {
    if (backend.workspaceMovesAvailable()) {
      stage = 10;
      move(false);
    } else {
      stage = 6;
      request(WindowCommand::Unfullscreen);
    }
  } else if (stage == 10 && (target != nullptr) && target->fullscreen && inactive != workspaces.end() &&
             target->workspace_id == inactive->id) {
    stage = 6;
    request(WindowCommand::Unfullscreen);
  } else if (stage == 6 && (target != nullptr) && !target->fullscreen) {
    stage = 7;
    request(WindowCommand::Close);
  } else if (stage == 7 && (target == nullptr)) {
    if (backend.requestWindowCommand(identifier, WindowCommand::Activate) != WindowCommandResult::InvalidWindow) {
      QCoreApplication::exit(5);
      return;
    }
    if (backend.workspaceMovesAvailable() && active != workspaces.end() && inactive != workspaces.end() &&
        (backend.requestWorkspaceMove(identifier, inactive->id, active->id) != 0U)) {
      QCoreApplication::exit(12);
      return;
    }
    stage = 11;
    std::println("labwc negotiated protocol v{}: inventory, commands and stale IDs passed", version);
    QCoreApplication::exit(0);
  }
}
}  // namespace

// NOLINTNEXTLINE(readability-function-cognitive-complexity)  // Keep the asynchronous test fixture in one scope.
int main(int argc, char* argv[]) {
  QGuiApplication app(argc, argv);
  QGuiApplication::setQuitOnLastWindowClosed(false);
  const int version = QCoreApplication::arguments().value(1).toInt();
  if (version < 1 || version > 5) {
    return 1;
  }
  LabwcBackend backend(nullptr, std::min(version, 3), version);
  auto* mover = qobject_cast<WorkspaceWindowMover*>(&backend);
  if ((mover == nullptr) || mover->workspaceMovesAvailable() ||
      (mover->requestWorkspaceMove("missing", "a", "b") != 0U)) {
    return 9;
  }
  QRasterWindow window;
  window.setTitle("labwc-version-smoke");
  window.resize(320, 200);
  QString identifier;
  int stage = 0;
  const auto request = [&](WindowCommand command) {
    if (backend.requestWindowCommand(identifier, command) != WindowCommandResult::Accepted) {
      QCoreApplication::exit(2);
    }
  };
  auto* provider = qobject_cast<WorkspaceLayoutProvider*>(&backend);
  if ((provider == nullptr) || !provider->workspaceLayout().outputs.isEmpty()) {
    return 13;
  }
  const bool spatial = version >= 4 && qEnvironmentVariableIntValue("HOLONIGHT_EXPECT_MEMBERSHIP") == 1;
  bool resubscribed = false;
  CompositorSnapshot latest;
  const auto advance = [&] {
    const auto layout = provider->workspaceLayout();
    if (!spatial && (!layout.outputs.isEmpty() || !layout.windows.isEmpty())) {
      QCoreApplication::exit(14);
      return;
    }
    const auto* target = findWindow(latest, window.title());
    if (spatial) {
      if (layout.outputs.size() != qEnvironmentVariableIntValue("WLR_HEADLESS_OUTPUTS")) {
        return;
      }
      if (target && !target->minimized) {
        if (layout.windows.size() != 1 || layout.windows.first().window_id != target->id ||
            layout.windows.first().workspace_id != target->workspace_id || !layout.windows.first().rect.isValid()) {
          return;
        }
        if (!resubscribed) {
          resubscribed = true;
          provider->setLayoutSubscribed(false);
          if (!provider->workspaceLayout().windows.isEmpty() || !provider->workspaceLayout().outputs.isEmpty()) {
            QCoreApplication::exit(15);
          }
          provider->setLayoutSubscribed(true);
          return;
        }
      } else if (!layout.windows.isEmpty()) {
        return;
      }
    }
    advanceProtocol(latest, backend, window, version, identifier, stage, request);
  };
  QObject::connect(&provider->layoutEvents, &WorkspaceLayoutEvents::changed, &app, advance, Qt::QueuedConnection);
  QObject::connect(&backend, &CompositorBackend::snapshotReady, &app, [&](const CompositorSnapshot& snapshot) {
    latest = snapshot;
    advance();
  });
  provider->setLayoutSubscribed(true);
  QTimer::singleShot(12000, &app, [&] { QCoreApplication::exit(6); });
  backend.start();
  window.show();
  return QGuiApplication::exec();
}
