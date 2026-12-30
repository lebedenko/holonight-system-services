#pragma once

#include "CompositorSnapshot.h"

#include <QSet>

#include <utility>

// Null means unresolved. An empty committed ID represents a pinned window.
struct LabwcAssignment {
  std::optional<QString> pending;
  std::optional<QString> committed;

  std::optional<QString> pending_capture;
  std::optional<QString> capture;

  void setCapture(const QString& identifier) {
    pending_capture = identifier.isEmpty() ? std::nullopt : std::optional(identifier);
  }
  void assign(const QString& identifier, uint32_t pinned) {
    pending.reset();
    if (pinned == 1) {
      pending = QString{};
    } else if (pinned == 0 && !identifier.isEmpty()) {
      pending = QStringLiteral("protocol:") + identifier;
    }
  }
  void commit() {
    committed = std::exchange(pending, std::nullopt);
    capture = std::exchange(pending_capture, std::nullopt);
  }
};

inline void projectLabwcMembership(CompositorSnapshot& snapshot, const QHash<QString, QString>& assignments,
                                   bool complete) {
  snapshot.capabilities.window_workspace_membership = true;
  QSet<QString> known;
  QSet<QString> occupied;
  for (const auto& workspace : std::as_const(snapshot.workspaces)) {
    known.insert(workspace.id);
  }
  for (auto& window : snapshot.windows) {
    window.workspace_id.reset();
    const auto assignment = assignments.constFind(window.id);
    if (assignment == assignments.cend()) {
      complete = false;
    } else if (!assignment->isEmpty()) {
      if (known.contains(*assignment)) {
        window.workspace_id = *assignment;
        occupied.insert(*assignment);
      } else {
        complete = false;
      }
    }
  }
  // occupied also gates exact card counts, so withhold assignment even for partial positive counts.
  for (auto& workspace : snapshot.workspaces) {
    workspace.occupied = complete ? std::optional(occupied.contains(workspace.id)) : std::nullopt;
  }
}
