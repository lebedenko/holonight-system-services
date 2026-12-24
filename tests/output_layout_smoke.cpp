#include "CompositorFactory.h"
#include "OutputArrangement.h"
#include "WorkspaceLayoutProvider.h"
#include "qwayland-holonight-output-layout-v1.h"

#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QProcess>
#include <QTest>
#include <QWaylandClientExtensionTemplate>

using Result = OutputArrangement::Result;

class LegacyOutput : public QWaylandClientExtensionTemplate<LegacyOutput>,
                     public QtWayland::holonight_output_layout_v1 {
 public:
  explicit LegacyOutput(int version) : QWaylandClientExtensionTemplate(version) { initialize(); }
  ~LegacyOutput() override {
    if (isInitialized()) destroy();
  }
  int outputs = 0;
  bool ready = false;
  bool pointer = false;
  void holonight_output_layout_v1_output(const QString&, const QString&, int32_t, int32_t, int32_t, int32_t) override {
    ++outputs;
  }
  void holonight_output_layout_v1_done(uint32_t, uint32_t) override { ready = true; }
  void holonight_output_layout_v1_pointer_output(const QString& value) override { pointer = !value.isEmpty(); }
};

int main(int argc, char** argv) {
  QGuiApplication app(argc, argv);
  const auto mode = app.arguments().value(1);
  auto* api = OutputArrangement::create(&app);
  auto* peer = OutputArrangement::create(&app);
  if (!api || !peer) return 1;
  if (mode == "stock") {
    QTest::qWait(400);
    return api->available() || peer->available();
  }
  if (!QTest::qWaitFor([&] { return api->available() && peer->available(); })) return 2;
  auto backend = createCompositorBackend("labwc");
  auto* overview = qobject_cast<WorkspaceLayoutProvider*>(backend.get());
  if (!overview) return 13;
  backend->start();
  overview->setLayoutSubscribed(true);
  const auto initial = api->snapshot();
  if (initial.outputs.size() != 2 || initial.busy) return 3;
  QStringList replies;
  for (int i = 0; i < 2; ++i) api->requestPointerOutput([&](const QString& name) { replies.append(name); });
  if (!QTest::qWaitFor([&] { return replies.size() == 2; })) return 15;
  for (const auto& name : replies) {
    if (mode == "locked" ? !name.isEmpty()
                         : name != initial.outputs[0].connector && name != initial.outputs[1].connector)
      return 16;
  }
  const auto a = initial.outputs[0].geometry;
  const auto b = initial.outputs[1].geometry;
  qInfo() << mode << initial.outputs[0].connector << a << initial.outputs[1].connector << b;
  const QList<QPoint> draft{{-a.width(), 80}, {}};
  if (mode == "locked") {
    bool rejected = false;
    QObject::connect(api, &OutputArrangement::result, &app,
                     [&](Result result) { rejected = result == Result::Rejected; });
    api->preview(initial.generation, draft);
    return !QTest::qWaitFor([&] { return rejected; }) || api->snapshot().busy;
  }
  if (!initial.supportsConfiguration || initial.outputs.first().identity.isEmpty()) return 17;
  if (mode == "restored")
    return a.topLeft() != QPoint(-a.width(), 80) || b.topLeft() != QPoint() || initial.outputs.first().scale != 1.25f;
  if (mode == "locking") {
    bool cancelled = false;
    QObject::connect(api, &OutputArrangement::result, &app, [&](Result r) { cancelled = r == Result::Cancelled; });
    api->previewConfiguration(initial.generation,
                              {{{}, 0, 180}, {{int(initial.outputs[0].currentMode.pixels.width() / 1.5f), 0}, 0, 0}});
    if (!QTest::qWaitFor([&] { return api->snapshot().ownsPreview; })) return 18;
    QFile ready(QDir::homePath() + "/preview");
    if (!ready.open(QIODevice::WriteOnly)) return 19;
    ready.write("1");
    ready.close();
    return !QTest::qWaitFor([&] { return cancelled && api->snapshot().outputs == initial.outputs; });
  }
  if (a.y() || b.y() || !(a.x() == b.width() && !b.x()) && !(b.x() == a.width() && !a.x())) return 4;
  QList<Result> results;
  QObject::connect(api, &OutputArrangement::result, &app, [&](Result r) { results.append(r); });
  auto expect = [&](Result r, int ms = 3000) {
    return QTest::qWaitFor([&] { return !results.empty(); }, ms) && results.takeFirst() == r;
  };
  if (mode == "test") {
    LegacyOutput one(1), two(2);
    two.get_pointer_output();
    if (!QTest::qWaitFor([&] { return one.ready && two.ready && two.pointer; }) || one.outputs != 2 || two.outputs != 2)
      return 20;
    for (const auto& config : QList<OutputConfiguration>{{{}, 1, 0}, {{}, 0, 119}, {{}, 0, 361}}) {
      api->previewConfiguration(initial.generation, {config, {{a.width(), 0}, 0, 0}});
      if (!expect(Result::Rejected)) return 21;
    }
    api->preview(initial.generation + 1, draft);
    if (!expect(Result::Rejected)) return 5;
    for (auto point : {QPoint{}, QPoint{a.width(), a.height()}, QPoint{a.width() + 1, 0}}) {
      api->preview(initial.generation, {{}, point});
      if (!expect(Result::Rejected)) return 6;
    }
  }
  const QSize scaled(int(a.width() / 1.25f), int(a.height() / 1.25f));
  const QPoint left(-scaled.width(), 80);
  api->previewConfiguration(initial.generation, {{left, 0, 150}, {{}, 0, 0}});
  if (!expect(Result::Previewing) || !QTest::qWaitFor([&] { return peer->snapshot().busy && api->snapshot().busy; }))
    return 7;
  if (!api->snapshot().ownsPreview || peer->snapshot().ownsPreview || api->snapshot().outputs[0].scale != 1.25f ||
      api->snapshot().generation == initial.generation)
    return 22;
  if (!QTest::qWaitFor([&] {
        const auto outputs = overview->workspaceLayout().outputs;
        return outputs.size() == 2 && outputs.contains(QRectF(left, scaled)) &&
               outputs.contains(QRectF(draft[1], b.size()));
      }))
    return 14;
  const auto serial = api->snapshot().generation;
  if (mode == "disconnect") {
    delete api;
    return !QTest::qWaitFor([&] { return !peer->snapshot().busy && peer->snapshot().outputs == initial.outputs; });
  }
  if (mode == "hotplug") {
    if (QProcess::execute("wtype", {"-s", "300", "-k", "F12"}) != 0) return 8;
    return !expect(Result::Cancelled) || api->snapshot().outputs.size() != 1 || api->snapshot().outputs[0].scale != 1;
  }
  if (mode == "test") {
    bool rejected = false;
    QObject::connect(peer, &OutputArrangement::result, &app, [&](Result r) { rejected = r == Result::Rejected; });
    if (QProcess::execute("wlr-randr", {"--output", initial.outputs[0].connector, "--off"}) == 0) return 23;
    peer->preview(serial, draft);
    if (!QTest::qWaitFor([&] { return rejected; })) return 9;
    api->confirm(initial.generation);
    if (!expect(Result::Rejected)) return 10;
    api->revert(serial);
    if (!expect(Result::Reverted) || api->snapshot().outputs != initial.outputs) return 11;
    api->previewConfiguration(api->snapshot().generation, {{left, 0, 150}, {{}, 0, 0}});
    if (!expect(Result::Previewing) || !expect(Result::Cancelled, 17000) || api->snapshot().outputs != initial.outputs)
      return 12;
    return 0;
  }
  api->confirm(serial);
  if (mode == "save-failure") return !expect(Result::SaveFailed) || api->snapshot().outputs != initial.outputs;
  return !expect(Result::Confirmed) || api->snapshot().busy;
}
