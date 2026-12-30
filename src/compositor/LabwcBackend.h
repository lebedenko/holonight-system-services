#pragma once

#include "GenericBackend.h"
#include "WorkspaceLayoutProvider.h"
#include "WorkspaceWindowMover.h"
#include "WorkspaceWindowPlacer.h"
#include "qwayland-wlr-foreign-toplevel-management-unstable-v1.h"

class LabwcProtocol;
class LabwcLayout;
class LabwcMembership;
class LabwcObservation;
class LabwcWindow;

class LabwcBackend final : public CompositorBackend,
                           public WorkspaceWindowMover,
                           public WorkspaceLayoutProvider,
                           public WorkspaceWindowPlacer {
  Q_OBJECT
  Q_INTERFACES(WorkspaceWindowMover WorkspaceLayoutProvider WorkspaceWindowPlacer)
 public:
  LabwcBackend(const LabwcBackend&) = delete;
  LabwcBackend& operator=(const LabwcBackend&) = delete;
  LabwcBackend(LabwcBackend&&) = delete;
  LabwcBackend& operator=(LabwcBackend&&) = delete;
  explicit LabwcBackend(QObject* parent = nullptr, int maximum_protocol_version = 3, int membership_version = 5);
  ~LabwcBackend() override;
  [[nodiscard]] bool workspaceMovesAvailable() const override;
  quint32 requestWorkspaceMove(const QString& window, const QString& source, const QString& destination) override;
  [[nodiscard]] PlacementCapabilities placementCapabilities() const override { return capabilities_; }
  quint32 requestPlacement(const QString& window, const QString& source, const QString& destination, quint32 output,
                           quint32 topology, QPoint position) override;
  void setLayoutSubscribed(bool subscribed) override;
  [[nodiscard]] WorkspaceLayout workspaceLayout() const override { return layout_; }
  void start() override;
  WindowCommandResult requestWindowCommand(const QString& identifier, WindowCommand command) override;
  void activateWorkspace(const QString& identifier) override;

 private:
  friend class LabwcProtocol;
  friend class LabwcLayout;
  void reconcileLayout();
  void commitLayout(WorkspaceLayout layout, PlacementCapabilities capabilities = {});
  PlacementCapabilities capabilities_;
  bool layout_requested_{false};
  WorkspaceLayout layout_;
  std::unique_ptr<LabwcLayout> subscription_;
  friend class LabwcObservation;
  friend class LabwcWindow;
  void connectProtocol();
  void protocolFinished();
  void schedulePublish();
  void publish();
  int maximum_protocol_version_;
  int membership_version_;
  quint32 move_serial_{0};
  GenericBackend workspace_;
  CompositorSnapshot workspace_snapshot_;
  std::unique_ptr<LabwcProtocol> protocol_;
  std::unique_ptr<LabwcMembership> membership_;
  QList<LabwcWindow*> windows_;
  QTimer reconnect_timer_;
  quint64 activation_order_{0};
  bool available_{false};
  bool publish_pending_{false};
};
