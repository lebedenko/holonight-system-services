#include <QCoreApplication>

#include <holonight_system/compositor/CompositorFactory.h>
#include <holonight_system/compositor/KeyboardLayout.h>
#include <holonight_system/compositor/KeyboardShortcuts.h>
#include <holonight_system/compositor/OutputArrangement.h>
#include <holonight_system/compositor/SwayInputObserver.h>
#include <holonight_system/compositor/WorkspaceLayoutProvider.h>
#include <holonight_system/compositor/WorkspaceWindowMover.h>
#include <holonight_system/compositor/WorkspaceWindowPlacer.h>
int main(int argc, char** argv) {
  OutputSnapshot snapshot;
  DesktopOutput output;
  if (!output.enabled || !OutputConfiguration{}.enabled || snapshot.supportsEnablement) return 5;
  output.currentMode = {1, {1920, 1080}, 59940, true};
  output.modes.append(output.currentMode);
  snapshot.outputs.append(output);
  if (snapshot.supportsConfiguration || snapshot.outputs.first().modes.first().refreshMilliHz != 59940) return 4;
  QCoreApplication app(argc, argv);
  if (!KeyboardShortcuts::available("labwc", "window.close")) return 7;
  if (KeyboardShortcuts::renderPersonalHyprland({{"window.close", "Super+q"}}).isEmpty()) return 8;
  if (KeyboardLayout::create(&app) || KeyboardConfiguration{}.generation != 0) return 6;
  if (OutputArrangement::create(&app)) return 3;
  const HoloNight::System::SwayInputObserver input;
  if (!input.layoutName().isEmpty()) {
    return 1;
  }
  auto backend = createCompositorBackend(QStringLiteral("unsupported"));
  if (qobject_cast<WorkspaceWindowPlacer*>(backend.get()) || qobject_cast<WorkspaceLayoutProvider*>(backend.get()) ||
      qobject_cast<WorkspaceWindowMover*>(backend.get())) {
    return 2;
  }
  bool reported_unavailable = false;
  QObject::connect(
      backend.get(), &CompositorBackend::snapshotReady, [&reported_unavailable](const CompositorSnapshot& snapshot) {
        reported_unavailable = !snapshot.connected && snapshot.windows.isEmpty() && !snapshot.diagnostic.isEmpty();
      });
  backend->start();
  return reported_unavailable ? 0 : 1;
}
