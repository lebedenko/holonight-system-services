#pragma once

#include <QHash>
#include <QObject>
#include <QRectF>

// NOLINTNEXTLINE(performance-enum-size)  // Preserve the public enum ABI.
enum class PlacementPolicy : quint32 { Fixed, Floating, Maximized, Fullscreen, Tiled };

struct PlacementOutput {
  quint32 id;
  QRectF usable;
  bool operator==(const PlacementOutput&) const = default;
};

// Parallel to WorkspaceLayout.outputs in the same committed batch.
struct PlacementCapabilities {
  quint32 topology{};
  QList<PlacementOutput> outputs;
  QHash<QString, PlacementPolicy> policies;
  QHash<QString, QHash<quint32, QRectF>> tile_targets;
  bool operator==(const PlacementCapabilities&) const = default;
};

class WorkspacePlacementEvents final : public QObject {
  Q_OBJECT
 Q_SIGNALS:
  void finished(quint32 serial, bool accepted);
};

// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions)  // The QObject member prevents copying and moving.
class WorkspaceWindowPlacer {
 public:
  virtual ~WorkspaceWindowPlacer() = default;
  [[nodiscard]] virtual PlacementCapabilities placementCapabilities() const = 0;
  virtual quint32 requestPlacement(const QString& window, const QString& source, const QString& destination,
                                   quint32 output, quint32 topology, QPoint position) = 0;
  // NOLINTNEXTLINE(readability-identifier-naming)  // Published API spelling.
  WorkspacePlacementEvents placementEvents;
};

Q_DECLARE_INTERFACE(WorkspaceWindowPlacer, "org.holonight.WorkspaceWindowPlacer/1.0")
