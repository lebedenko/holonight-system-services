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

#include <array>
#include <span>

using Result = OutputArrangement::Result;

class LegacyOutput : public QWaylandClientExtensionTemplate<LegacyOutput>,
                     public QtWayland::holonight_output_layout_v1 {
 public:
  explicit LegacyOutput(int version) : QWaylandClientExtensionTemplate(version) { initialize(); }
  Q_DISABLE_COPY_MOVE(LegacyOutput)
  ~LegacyOutput() override {
    if (isInitialized()) {
      destroy();
    }
  }
  int outputs = 0;
  bool ready = false;
  bool pointer = false;
  QList<Result> results;
  void holonight_output_layout_v1_result(uint32_t status) override { results.append(static_cast<Result>(status)); }
  void holonight_output_layout_v1_output(const QString& /*connector*/, const QString& /*description*/, int32_t /*left*/,
                                         int32_t /*top*/, int32_t /*width*/, int32_t /*height*/) override {
    ++outputs;
  }
  void holonight_output_layout_v1_done(uint32_t /*generation*/, uint32_t /*busy*/) override { ready = true; }
  void holonight_output_layout_v1_pointer_output(const QString& value) override { pointer = !value.isEmpty(); }
};

// NOLINTNEXTLINE(readability-function-cognitive-complexity)  // Ordered scenarios share exit codes.
int main(int argc, char** argv) {
  QGuiApplication app(argc, argv);
  const auto mode = QGuiApplication::arguments().value(1);
  auto* api = OutputArrangement::create(&app);
  auto* peer = OutputArrangement::create(&app);
  if ((api == nullptr) || (peer == nullptr)) {
    return 1;
  }
  if (mode == "stock") {
    QTest::qWait(400);
    return static_cast<int>(api->available() || peer->available());
  }
  if (!QTest::qWaitFor([&] { return api->available() && peer->available(); })) {
    return 2;
  }
  auto backend = createCompositorBackend("labwc");
  auto* overview = qobject_cast<WorkspaceLayoutProvider*>(backend.get());
  if (overview == nullptr) {
    return 13;
  }
  backend->start();
  overview->setLayoutSubscribed(true);
  const auto initial = api->snapshot();
  if (initial.outputs.size() != 2 || initial.busy) {
    return 3;
  }
  QStringList replies;
  for (int i = 0; i < 2; ++i) {
    api->requestPointerOutput([&](const QString& name) { replies.append(name); });
  }
  if (!QTest::qWaitFor([&] { return replies.size() == 2; })) {
    return 15;
  }
  for (const auto& name : replies) {
    if (mode == "locked" ? !name.isEmpty()
                         : name != initial.outputs[0].connector && name != initial.outputs[1].connector) {
      return 16;
    }
  }
  const auto first = initial.outputs[0].geometry;
  const auto second = initial.outputs[1].geometry;
  qInfo() << mode << initial.outputs[0].connector << first << initial.outputs[1].connector << second;
  const QList<QPoint> draft{{-first.width(), 80}, {}};
  if (mode == "locked") {
    bool rejected = false;
    QObject::connect(api, &OutputArrangement::result, &app,
                     [&](Result result) { rejected = result == Result::Rejected; });
    api->preview(initial.generation, draft);
    return static_cast<int>(!QTest::qWaitFor([&] { return rejected; }) || api->snapshot().busy);
  }
  if (!initial.supportsEnablement || !initial.supportsConfiguration || initial.outputs.first().identity.isEmpty()) {
    return 17;
  }
  if (mode == "restored") {
    return static_cast<int>(first.topLeft() != QPoint(-first.width(), 80) || second.topLeft() != QPoint() ||
                            initial.outputs.first().scale != 1.25F);
  }
  if (mode == "locking") {
    bool cancelled = false;
    QObject::connect(api, &OutputArrangement::result, &app,
                     [&](Result status) { cancelled = status == Result::Cancelled; });
    api->previewConfiguration(
        initial.generation,
        {
            {.position = {}, .modeId = 0, .scale120 = 180},
            {
                .position =
                    {
                        static_cast<int>(static_cast<float>(initial.outputs[0].currentMode.pixels.width()) / 1.5F),
                        0,
                    },
                .modeId = 0,
                .scale120 = 0,
                .enabled = false,
            },
        });
    if (!QTest::qWaitFor([&] { return api->snapshot().ownsPreview; })) {
      return 18;
    }
    QFile ready(QDir::homePath() + "/preview");
    if (!ready.open(QIODevice::WriteOnly)) {
      return 19;
    }
    ready.write("1");
    ready.close();
    return static_cast<int>(!QTest::qWaitFor([&] { return cancelled && api->snapshot().outputs == initial.outputs; }));
  }
  QList<Result> results;
  QObject::connect(api, &OutputArrangement::result, &app, [&](Result status) { results.append(status); });
  auto expect = [&](Result status, int timeout = 3000) {
    return QTest::qWaitFor([&] { return !results.empty(); }, timeout) && results.takeFirst() == status;
  };
  if (mode == "wake" || mode == "wake-keep" || mode == "wake-unplug") {
    // A sleeping DP monitor may briefly disappear and return with a new
    // output object. Preview a non-default scale to detect lost state.
    if (initial.outputs[1].connector != "HEADLESS-1" || initial.outputs[1].enabled) {
      return 36;
    }
    api->previewConfiguration(initial.generation, {
                                                      {.position = {}, .modeId = 0, .scale120 = 0},
                                                      {.position = {first.width(), 0}, .modeId = 0, .scale120 = 180},
                                                  });
    if (!expect(Result::Previewing)) {
      return 37;
    }
    const auto preview = api->snapshot();
    if (QProcess::execute("wtype", {"-s", "300", "-k", "F12"}) != 0 ||
        !QTest::qWaitFor([&] { return api->snapshot().outputs.size() == 1; })) {
      return 38;
    }
    auto absent = api->snapshot();
    if (!absent.ownsPreview || !absent.outputs.first().enabled) {
      return 39;
    }
    api->confirm(absent.generation);
    if (!expect(Result::Rejected)) {
      return 40;
    }
    if (mode == "wake-unplug") {
      return static_cast<int>(!expect(Result::Cancelled, 5000) || api->snapshot().busy ||
                              !api->snapshot().outputs.first().enabled);
    }
    auto matches = [&](const OutputSnapshot& expected) {
      auto actual = api->snapshot().outputs;
      if (actual.size() != 2) {
        return false;
      }
      // The virtual backend numbers descriptions anew on each connection.
      actual[1].description = expected.outputs[1].description;
      return actual == expected.outputs;
    };
    if (QProcess::execute("wtype", {"-s", "1500", "-k", "F11"}) != 0 ||
        !QTest::qWaitFor([&] { return matches(preview) && api->snapshot().ownsPreview; })) {
      return 41;
    }
    if (mode == "wake-keep") {
      api->confirm(api->snapshot().generation);
      return static_cast<int>(!expect(Result::Confirmed) || api->snapshot().busy || !matches(preview));
    }
    api->revert(api->snapshot().generation);
    return static_cast<int>(!expect(Result::Reverted) || !matches(initial));
  }
  if (mode == "external" || mode == "unplug" || mode == "reconnect" || mode == "interrupt") {
    auto enabled = [](const OutputSnapshot& state, const QString& name) {
      for (const auto& output : state.outputs) {
        if (output.connector == name) {
          return output.enabled;
        }
      }
      return false;
    };
    if (mode == "external" || mode == "interrupt") {
      if (!initial.outputs[0].enabled || !initial.outputs[1].enabled) {
        return 24;
      }
      api->previewConfiguration(initial.generation, {
                                                        {.position = {}, .modeId = 0, .scale120 = 0, .enabled = false},
                                                        {.position = {}, .modeId = 0, .scale120 = 0, .enabled = false},
                                                    });
      if (!expect(Result::Rejected)) {
        return 25;
      }
      QList<OutputConfiguration> config;
      for (const auto& output : initial.outputs) {
        config.append({
            .position = output.geometry.topLeft(),
            .modeId = 0,
            .scale120 = 0,
            .enabled = output.connector == "HEADLESS-1",
        });
      }
      api->previewConfiguration(initial.generation, config);
      if (!expect(Result::Previewing)) {
        return 26;
      }
      if (mode == "external") {
        api->confirm(api->snapshot().generation);
        if (!expect(Result::Confirmed)) {
          return 27;
        }
      }
    }
    if (!enabled(api->snapshot(), "HEADLESS-1") || enabled(api->snapshot(), "HEADLESS-2")) {
      return 28;
    }
    LegacyOutput one(1);
    LegacyOutput two(2);
    LegacyOutput three(3);
    two.get_pointer_output();
    if (!QTest::qWaitFor([&] {
          return one.ready && two.pointer && three.ready && overview->workspaceLayout().outputs.size() == 1;
        }) ||
        one.outputs != 1 || two.outputs != 1 || three.outputs != 1) {
      return 29;
    }
    if (mode == "external") {
      // Legacy clients submit active tuples only. A rollback must retain
      // the disabled head and its configuration in the v4 snapshot.
      const auto confirmed = api->snapshot();
      const std::array<qint32, 4> tuple{32, 64, 0, 0};
      three.configure(confirmed.generation, QByteArray(QByteArrayView(std::as_bytes(std::span{tuple}))));
      if (!QTest::qWaitFor([&] { return !three.results.empty() && api->snapshot().busy; }) ||
          three.results.takeFirst() != Result::Previewing || enabled(api->snapshot(), "HEADLESS-2")) {
        return 34;
      }
      three.revert(api->snapshot().generation);
      return static_cast<int>(!QTest::qWaitFor([&] { return !three.results.empty() && !api->snapshot().busy; }) ||
                              three.results.takeFirst() != Result::Reverted ||
                              api->snapshot().outputs != confirmed.outputs);
    }
    if (mode == "reconnect") {
      api->previewConfiguration(initial.generation, {
                                                        {.position = {}, .modeId = 0, .scale120 = 0},
                                                        {.position = {first.width(), 0}, .modeId = 0, .scale120 = 0},
                                                    });
      if (!expect(Result::Previewing) || !api->snapshot().outputs[0].enabled || !api->snapshot().outputs[1].enabled) {
        return 30;
      }
      api->revert(api->snapshot().generation);
      return static_cast<int>(!expect(Result::Reverted) || api->snapshot().outputs != initial.outputs);
    }
    if (QProcess::execute("wtype", {"-s", "300", "-k", "F12"}) != 0) {
      return 31;
    }
    if (mode == "interrupt" && !expect(Result::Cancelled)) {
      return 32;
    }
    if (!QTest::qWaitFor(
            [&] { return api->snapshot().outputs.size() == 1 && enabled(api->snapshot(), "HEADLESS-2"); })) {
      return 33;
    }
    if (mode == "interrupt") {
      return 0;
    }
    // Save a distinct single-monitor scale, then verify the same profile
    // after reconnecting and disconnecting the confirmed external pair.
    if (QGuiApplication::arguments().value(2) == "save-single") {
      api->previewConfiguration(api->snapshot().generation, {{.position = {}, .modeId = 0, .scale120 = 150}});
      if (!expect(Result::Previewing)) {
        return 35;
      }
      api->confirm(api->snapshot().generation);
      return static_cast<int>(!expect(Result::Confirmed) || api->snapshot().outputs.first().scale != 1.25F);
    }
    if (QGuiApplication::arguments().value(2) == "check-single") {
      return static_cast<int>(!QTest::qWaitFor([&] { return api->snapshot().outputs.first().scale == 1.25F; }));
    }
    return 0;
  }
  if ((first.y() != 0) || (second.y() != 0) ||
      ((first.x() != second.width() || second.x() != 0) && (second.x() != first.width() || first.x() != 0))) {
    return 4;
  }
  if (mode == "test") {
    LegacyOutput one(1);
    LegacyOutput two(2);
    two.get_pointer_output();
    if (!QTest::qWaitFor([&] { return one.ready && two.ready && two.pointer; }) || one.outputs != 2 ||
        two.outputs != 2) {
      return 20;
    }
    for (const auto& config : QList<OutputConfiguration>{
             {.position = {}, .modeId = 1, .scale120 = 0},
             {.position = {}, .modeId = 0, .scale120 = 119},
             {.position = {}, .modeId = 0, .scale120 = 361},
         }) {
      api->previewConfiguration(initial.generation,
                                {config, {.position = {first.width(), 0}, .modeId = 0, .scale120 = 0}});
      if (!expect(Result::Rejected)) {
        return 21;
      }
    }
    api->preview(initial.generation + 1, draft);
    if (!expect(Result::Rejected)) {
      return 5;
    }
    for (auto point : {QPoint{}, QPoint{first.width(), first.height()}, QPoint{first.width() + 1, 0}}) {
      api->preview(initial.generation, {{}, point});
      if (!expect(Result::Rejected)) {
        return 6;
      }
    }
  }
  const QSize scaled(static_cast<int>(static_cast<float>(first.width()) / 1.25F),
                     static_cast<int>(static_cast<float>(first.height()) / 1.25F));
  const QPoint left(-scaled.width(), 80);
  const bool disable = mode == "disconnect" || mode == "save-failure";
  api->previewConfiguration(initial.generation, {
                                                    {.position = left, .modeId = 0, .scale120 = 150},
                                                    {.position = {}, .modeId = 0, .scale120 = 0, .enabled = !disable},
                                                });
  if (!expect(Result::Previewing) || !QTest::qWaitFor([&] { return peer->snapshot().busy && api->snapshot().busy; })) {
    return 7;
  }
  if (!api->snapshot().ownsPreview || peer->snapshot().ownsPreview || api->snapshot().outputs[0].scale != 1.25F ||
      api->snapshot().generation == initial.generation) {
    return 22;
  }
  if (!QTest::qWaitFor([&] {
        const auto outputs = overview->workspaceLayout().outputs;
        return outputs.size() == (disable ? 1 : 2) && outputs.contains(QRectF(left, scaled)) &&
               (disable || outputs.contains(QRectF(draft[1], second.size())));
      })) {
    return 14;
  }
  const auto serial = api->snapshot().generation;
  if (mode == "disconnect") {
    delete api;
    return static_cast<int>(
        !QTest::qWaitFor([&] { return !peer->snapshot().busy && peer->snapshot().outputs == initial.outputs; }));
  }
  if (mode == "hotplug") {
    if (QProcess::execute("wtype", {"-s", "300", "-k", "F12"}) != 0) {
      return 8;
    }
    return static_cast<int>(!expect(Result::Cancelled) || api->snapshot().outputs.size() != 1 ||
                            api->snapshot().outputs[0].scale != 1);
  }
  if (mode == "test") {
    bool rejected = false;
    QObject::connect(peer, &OutputArrangement::result, &app,
                     [&](Result status) { rejected = status == Result::Rejected; });
    if (QProcess::execute("wlr-randr", {"--output", initial.outputs[0].connector, "--off"}) == 0) {
      return 23;
    }
    peer->preview(serial, draft);
    if (!QTest::qWaitFor([&] { return rejected; })) {
      return 9;
    }
    api->confirm(initial.generation);
    if (!expect(Result::Rejected)) {
      return 10;
    }
    api->revert(serial);
    if (!expect(Result::Reverted) || api->snapshot().outputs != initial.outputs) {
      return 11;
    }
    api->previewConfiguration(api->snapshot().generation,
                              {
                                  {.position = left, .modeId = 0, .scale120 = 150},
                                  {.position = {}, .modeId = 0, .scale120 = 0, .enabled = false},
                              });
    if (!expect(Result::Previewing) || !expect(Result::Cancelled, 17000) ||
        api->snapshot().outputs != initial.outputs) {
      return 12;
    }
    return 0;
  }
  api->confirm(serial);
  if (mode == "save-failure") {
    return static_cast<int>(!expect(Result::SaveFailed) || api->snapshot().outputs != initial.outputs);
  }
  return static_cast<int>(!expect(Result::Confirmed) || api->snapshot().busy);
}
