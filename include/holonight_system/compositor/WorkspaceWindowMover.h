#pragma once

#include <QObject>

class WorkspaceMoveEvents final : public QObject {
  Q_OBJECT
 Q_SIGNALS:
  void rejected(quint32 serial);
};

// Optional extension. A nonzero cookie means submitted. Only snapshot membership
// confirms success. Disconnection and window closure invalidate pending cookies.
// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions)  // The QObject member prevents copying and moving.
class WorkspaceWindowMover {
 public:
  virtual ~WorkspaceWindowMover() = default;
  [[nodiscard]] virtual bool workspaceMovesAvailable() const = 0;
  virtual quint32 requestWorkspaceMove(const QString& window, const QString& source, const QString& destination) = 0;
  // NOLINTNEXTLINE(readability-identifier-naming)  // Published API spelling.
  WorkspaceMoveEvents moveEvents;
};

Q_DECLARE_INTERFACE(WorkspaceWindowMover, "org.holonight.WorkspaceWindowMover/1.0")
