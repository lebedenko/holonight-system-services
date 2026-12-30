#pragma once

#include <QObject>
#include <QRectF>

struct WorkspacePlacement {
  QString window_id;
  QString workspace_id;
  QRectF rect;
  bool operator==(const WorkspacePlacement&) const = default;
};

// One complete batch in global logical coordinates, bottom to top per workspace.
struct WorkspaceLayout {
  QList<QRectF> outputs;
  QList<WorkspacePlacement> windows;
  bool operator==(const WorkspaceLayout&) const = default;
};

class WorkspaceLayoutEvents final : public QObject {
  Q_OBJECT
 Q_SIGNALS:
  void changed();
};

// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions)  // The QObject member prevents copying and moving.
class WorkspaceLayoutProvider {
 public:
  virtual ~WorkspaceLayoutProvider() = default;
  virtual void setLayoutSubscribed(bool subscribed) = 0;
  [[nodiscard]] virtual WorkspaceLayout workspaceLayout() const = 0;
  // NOLINTNEXTLINE(readability-identifier-naming)  // Published API spelling.
  WorkspaceLayoutEvents layoutEvents;
};

Q_DECLARE_INTERFACE(WorkspaceLayoutProvider, "org.holonight.WorkspaceLayoutProvider/1.0")
