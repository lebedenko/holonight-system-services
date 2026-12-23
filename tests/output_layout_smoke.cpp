#include "CompositorFactory.h"
#include "OutputArrangement.h"
#include "WorkspaceLayoutProvider.h"

#include <QGuiApplication>
#include <QProcess>
#include <QTest>

using Result = OutputArrangement::Result;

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
  if (mode == "restored") return a.topLeft() != QPoint(-a.width(), 80) || b.topLeft() != QPoint();
  if (a.y() || b.y() || !(a.x() == b.width() && !b.x()) && !(b.x() == a.width() && !a.x())) return 4;
  QList<Result> results;
  QObject::connect(api, &OutputArrangement::result, &app, [&](Result r) { results.append(r); });
  auto expect = [&](Result r, int ms = 3000) {
    return QTest::qWaitFor([&] { return !results.empty(); }, ms) && results.takeFirst() == r;
  };
  if (mode == "test") {
    api->preview(initial.generation + 1, draft);
    if (!expect(Result::Rejected)) return 5;
    for (auto point : {QPoint{}, QPoint{a.width(), a.height()}, QPoint{a.width() + 1, 0}}) {
      api->preview(initial.generation, {{}, point});
      if (!expect(Result::Rejected)) return 6;
    }
  }
  api->preview(initial.generation, draft);
  if (!expect(Result::Previewing) || !QTest::qWaitFor([&] { return peer->snapshot().busy && api->snapshot().busy; }))
    return 7;
  if (!QTest::qWaitFor([&] {
        const auto outputs = overview->workspaceLayout().outputs;
        return outputs.size() == 2 && outputs.contains(QRectF(draft[0], a.size())) &&
               outputs.contains(QRectF(draft[1], b.size()));
      }))
    return 14;
  const auto serial = api->snapshot().generation;
  if (mode == "disconnect") return 0;
  if (mode == "hotplug") {
    if (QProcess::execute("wlr-randr", {"--output", initial.outputs[0].connector, "--off"}) != 0) return 8;
    return !expect(Result::Cancelled) || api->snapshot().outputs.size() != 1 ||
           api->snapshot().outputs[0].geometry != b;
  }
  if (mode == "test") {
    bool rejected = false;
    QObject::connect(peer, &OutputArrangement::result, &app, [&](Result r) { rejected = r == Result::Rejected; });
    peer->preview(serial, draft);
    if (!QTest::qWaitFor([&] { return rejected; })) return 9;
    api->confirm(initial.generation);
    if (!expect(Result::Rejected)) return 10;
    api->revert(serial);
    if (!expect(Result::Reverted) || api->snapshot().outputs != initial.outputs) return 11;
    api->preview(api->snapshot().generation, draft);
    if (!expect(Result::Previewing) || !expect(Result::Cancelled, 17000) || api->snapshot().outputs != initial.outputs)
      return 12;
    return 0;
  }
  api->confirm(serial);
  return !expect(Result::Confirmed) || api->snapshot().busy;
}
