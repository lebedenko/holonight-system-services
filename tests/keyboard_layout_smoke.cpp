#include "KeyboardLayout.h"

#include <QGuiApplication>
#include <QTest>

// Run only against a disposable compositor with XKB_DEFAULT_LAYOUT=us,de.
int main(int argc, char** argv) {
  QGuiApplication app(argc, argv);
  const auto mode = QGuiApplication::arguments().value(1);
  auto* api = KeyboardLayout::create(&app);
  auto* peer = KeyboardLayout::create(&app);
  if ((api == nullptr) || (peer == nullptr)) {
    return 1;
  }
  if (mode == "stock") {
    QTest::qWait(400);
    return static_cast<int>(api->snapshot().generation != 0);
  }
  if (!QTest::qWaitFor([&] { return api->snapshot().generation && peer->snapshot().generation; })) {
    return 2;
  }
  const auto before = api->snapshot();
  using Result = KeyboardLayout::Result;
  QList<Result> results;
  for (auto* client : {api, peer}) {
    QObject::connect(client, &KeyboardLayout::result, [&results](Result status) { results.append(status); });
  }
  auto apply = [&](KeyboardLayout* client, const KeyboardConfiguration& config, Result expected) {
    client->apply(config);
    return QTest::qWaitFor([&] { return !results.isEmpty(); }) && results.takeFirst() == expected;
  };
  KeyboardConfiguration next{
      .generation = before.generation,
      .layouts = {"us", "us", "ua"},
      .variants = {"", "intl", ""},
      .initial = 2,
      .shortcut = "grp:win_space_toggle",
      .scope = "application",
  };
  if (mode == "restart") {
    return static_cast<int>(before != next);
  }
  if (before.layouts != QStringList{"us", "de"} || before.scope != "window") {
    return 3;
  }
  if (!api->canSelect()) {
    return 9;
  }
  auto select = [&](quint32 generation, quint32 index, const QString& name, Result expected) {
    api->selectLayout(generation, index, name);
    return QTest::qWaitFor([&] { return !results.isEmpty(); }) && results.takeFirst() == expected &&
           api->snapshot() == before && peer->snapshot() == before;
  };
  if (!select(before.generation, 1, "German", Result::Success) ||
      !select(before.generation, 2, "German", Result::Invalid) ||
      !select(before.generation, 1, "English (US)", Result::Stale) ||
      !select(before.generation + 1, 0, "English (US)", Result::Stale)) {
    return 10;
  }
  auto invalid = next;
  invalid.layouts[1] = "invalid";
  if (!apply(api, invalid, Result::Invalid) || api->snapshot() != before) {
    return 4;
  }
  if (mode == "readonly") {
    return static_cast<int>(!apply(api, next, Result::Persistence) || api->snapshot() != before);
  }
  if (!apply(api, next, Result::Success)) {
    return 5;
  }
  ++next.generation;
  if (api->snapshot() != next || peer->snapshot() != next) {
    return 6;
  }
  if (!apply(peer, before, Result::Stale) || peer->snapshot() != next) {
    return 7;
  }
  auto removed = next;
  removed.layouts = {"ua", "de"};
  removed.variants = {"", ""};
  removed.initial = 1;
  if (!apply(peer, removed, Result::Success)) {
    return 8;
  }
  next.generation = api->snapshot().generation;
  return static_cast<int>(!apply(api, next, Result::Success));
}
