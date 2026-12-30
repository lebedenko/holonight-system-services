// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Andrii L <lebeden@gmail.com>
#include "KeyboardShortcuts.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <gtest/gtest.h>

namespace {
using namespace KeyboardShortcuts;

TEST(KeyboardShortcuts, CatalogAndBackends) {
  EXPECT_EQ(actions().size(), 41);
  for (const auto& session : {"desktop", "labwc", "sway", "hyprland"}) {
    EXPECT_TRUE(available(session, "workspace.move-window.10"));
    EXPECT_TRUE(available(session, "shell.sidebar"));
    EXPECT_FALSE(available(session, "custom.command;exit"));
    EXPECT_FALSE(available(session, "workspace.activate.11"));
  }
  EXPECT_FALSE(available("desktop", "window.focus.left"));
  EXPECT_FALSE(available("sway", "window.minimize"));
  EXPECT_TRUE(available("hyprland", "window.maximize"));
  EXPECT_EQ(labwcAction("workspace.activate.9").value("to"), "9");
  EXPECT_EQ(labwcAction("custom.abc").value("command"), "holonight-shortcut dispatch custom.abc");
}

TEST(KeyboardShortcuts, DefaultsAlternativesAndExplicitDisable) {
  for (const auto* session : {"desktop", "labwc"}) {
    const auto projection = render(session,
                                   {
                                       {.id = "window.close", .combo = "Super+z"},
                                       {.id = "window.close", .combo = "Ctrl+z"},
                                       {.id = "window.next", .combo = {}},
                                   },
                                   "");
    EXPECT_EQ(projection.effective.size(), 5);
    EXPECT_EQ(projection.effective.value("Super+z"), "window.close");
    EXPECT_TRUE(projection.effective.value("Alt+F4").isEmpty());
    EXPECT_TRUE(projection.effective.value("Alt+Tab").isEmpty());
    EXPECT_EQ(render(session, {{.id = "shell.launcher", .combo = "Super+d"}}, "").conflicts.value("Super+d"),
              "window.show-desktop");
    EXPECT_TRUE(
        render(session, {{.id = "shell.launcher", .combo = "Super+d", .approved = true}}, "").conflicts.isEmpty());
  }
  EXPECT_EQ(render("sway", {{.id = "window.close", .combo = {}}}, ":bundled:").fragment, "unbindsym Mod4+Shift+q\n");
  EXPECT_TRUE(render("sway", {}, ":bundled:").fragment.isEmpty());
}

TEST(KeyboardShortcuts, TerminalDefaultsAndOverrides) {
  for (const auto* session : {"desktop", "labwc", "hyprland"}) {
    EXPECT_EQ(defaults(session).value("Super+Return"), "app.terminal");
    EXPECT_EQ(
        render(session, {{.id = "app.files", .combo = "Super+Return"}}, ":bundled:").conflicts.value("Super+Return"),
        "app.terminal");
    auto moved = render(
        session, {{.id = "app.terminal", .combo = "Super+t"}, {.id = "app.terminal", .combo = "Ctrl+t"}}, ":bundled:");
    EXPECT_EQ(moved.effective.value("Super+t"), "app.terminal");
    EXPECT_EQ(moved.effective.value("Ctrl+t"), "app.terminal");
    EXPECT_TRUE(moved.effective.contains("Super+Return"));
    EXPECT_TRUE(moved.effective["Super+Return"].isEmpty());
  }
  EXPECT_FALSE(defaults("sway").contains("Super+Return"));
  EXPECT_TRUE(render("sway", {{.id = "app.terminal", .combo = "Super+t"}}, ":bundled:")
                  .fragment.contains("exec holonight-shortcut terminal"));
  EXPECT_TRUE(renderPersonalHyprland({}).contains("terminalDefault"));
  EXPECT_FALSE(renderPersonalHyprland({{.id = "app.terminal", .combo = {}}}).contains("terminalDefault"));
  const QString marked = R"([{"key":"Return","modmask":64,"description":"HoloNight default: app.terminal"}])";
  const QString replaced =
      R"([{"keycode":36,"modmask":64,"description":"HoloNight managed: app.terminal [terminal]"}])";
  EXPECT_EQ(inspect("hyprland", replaced, nullptr).value("Super+Return"), "app.terminal");
  const QString personal = R"([{"key":"Return","modmask":64,"description":"app.terminal"}])";
  EXPECT_TRUE(render("hyprland", {{.id = "app.terminal", .combo = "Super+Return"}}, personal)
                  .conflicts.contains("Super+Return"));
  EXPECT_EQ(inspect("hyprland", marked, nullptr).value("Super+Return"), "app.terminal");
  EXPECT_TRUE(render("hyprland", {{.id = "app.terminal", .combo = "Super+Return"}}, marked).conflicts.isEmpty());
}

TEST(KeyboardShortcuts, PersonalSwayBindingsAndPartialInspection) {
  const QString native = "set $mod Mod4\nbindsym Shift+$mod+E exec example\nbindcode Mod4+40 kill\ninclude other\n";
  const auto projection =
      render("sway", {{.id = "shell.launcher", .combo = "Super+Shift+e"}, {.id = "shell.sidebar", .combo = "Super+d"}},
             native);
  EXPECT_FALSE(projection.complete);
  EXPECT_EQ(projection.conflicts.value("Super+Shift+e"), "exec example");
  EXPECT_EQ(projection.conflicts.value("Super+d"), "kill");
  EXPECT_TRUE(projection.fragment.isEmpty());
  EXPECT_EQ(render("sway", {{.id = "shell.sidebar", .combo = "Super+d", .approved = true}}, native).fragment,
            "unbindcode Mod4+40\nbindcode Mod4+40 exec holonight-shell --open-sidebar\n");
}

TEST(KeyboardShortcuts, IpcAndLuaInspection) {
  const QString ipc =
      R"([{"modmask":64,"key":"E","dispatcher":"exec"},{"modmask":64,"keycode":40,"description":"HoloNight managed: shell.sidebar"}])";
  const auto projection = render(
      "hyprland", {{.id = "custom.example", .combo = "Super+d"}, {.id = "shell.sidebar", .combo = "Super+e"}}, ipc);
  EXPECT_TRUE(projection.complete);
  EXPECT_EQ(projection.conflicts.value("Super+e"), "exec");
  EXPECT_TRUE(projection.fragment.contains("SUPER + code:40"));
  EXPECT_TRUE(projection.fragment.contains("holonight-shortcut dispatch custom.example"));
  const auto lua =
      render("hyprland", {{.id = "shell.sidebar", .combo = "Super+e"}}, "hl.bind(\"SUPER + E\", fn)\nrequire('other')");
  EXPECT_FALSE(lua.complete);
  EXPECT_TRUE(lua.fragment.isEmpty());
}

TEST(KeyboardShortcuts, DeviceBindingsAreNeverReplacedByAGenericUnbind) {
  const auto projection = render("sway", {{.id = "shell.launcher", .combo = "Super+d", .approved = true}},
                                 "bindsym --input-device=keyboard --release Mod4+d exec other\n");
  EXPECT_FALSE(projection.complete);
  EXPECT_EQ(projection.conflicts.value("Super+d"), "ambiguous");
  EXPECT_TRUE(projection.fragment.isEmpty());
}

TEST(KeyboardShortcuts, PersonalCandidatesUseCanonicalPositionsAndExplicitApproval) {
  const auto fragment = renderPersonalHyprland({
      {.id = "shell.launcher", .combo = "Shift+Mod4+V", .approved = true},
      {.id = "app.files", .combo = "Super+Shift+v"},
      {.id = "window.close", .combo = "Control+Super+Q"},
      {.id = "custom.bad;id", .combo = "Super+f"},
  });
  EXPECT_TRUE(fragment.contains(R"(combo = "Super+Shift+v", mask = 65, key = "v", code = 55)"));
  EXPECT_TRUE(fragment.contains(R"(combo = "Super+Ctrl+q", mask = 68)"));
  EXPECT_EQ(fragment.count("approved = true"), 1);
  EXPECT_EQ(fragment.count("approved = false"), 1);
  EXPECT_FALSE(fragment.contains("hl.unbind"));
  EXPECT_FALSE(fragment.contains("hl.bind"));
}

TEST(KeyboardShortcuts, UnsafePersonalBindingsRemainInactiveEvenWhenApproved) {
  const QString ipc = R"([{"key":"V","modmask":64,"submap":"resize"},{"keycode":26,"modmask":64,"longPress":true},
                           {"key":"q","modmask":64,"enabled":false},{"key":"f","modmask":64,"devices":["keyboard"]}])";
  const auto projection = render("hyprland",
                                 {
                                     {.id = "shell.launcher", .combo = "Super+v", .approved = true},
                                     {.id = "app.files", .combo = "Super+e", .approved = true},
                                     {.id = "window.close", .combo = "Super+q"},
                                     {.id = "window.maximize", .combo = "Super+f", .approved = true},
                                 },
                                 ipc);
  EXPECT_FALSE(projection.complete);
  EXPECT_EQ(projection.conflicts.size(), 3);
  EXPECT_EQ(projection.effective.value("Super+q"), "window.close");
}

TEST(KeyboardShortcuts, RepeatedApprovalRestoresTheMatchingHyprlandUnbind) {
  const auto projection =
      render("hyprland", {{.id = "shell.launcher", .combo = "Super+d", .approved = true}},
             R"([{"modmask":64,"keycode":40,"description":"HoloNight managed: shell.launcher [symbol]"}])");
  EXPECT_TRUE(projection.fragment.contains(R"x(hl.unbind("SUPER + d"))x"));
  EXPECT_TRUE(projection.fragment.contains("HoloNight managed: shell.launcher [symbol]"));
}

TEST(KeyboardShortcuts, ProtectsLayoutAndRefusesSyntaxInjection) {
  for (const auto* session : {"desktop", "labwc", "sway", "hyprland"}) {
    const auto projection = render(session,
                                   {
                                       {.id = "custom.a;exit", .combo = "Ctrl+e"},
                                       {.id = "shell.sidebar", .combo = "Ctrl+e\nexec injected"},
                                       {.id = "shell.launcher", .combo = "Super+space", .approved = true},
                                   },
                                   ":bundled:", "Super+space");
    EXPECT_EQ(projection.conflicts.size(), 3);
    EXPECT_TRUE(projection.fragment.isEmpty());
    EXPECT_EQ(projection.effective, render(session, {}, ":bundled:").effective);
  }
}

class Environment {
 public:
  explicit Environment(const char* name, const QString& value) : name(name), prior(qgetenv(name)) {
    qputenv(name, value.toUtf8());
  }
  Q_DISABLE_COPY_MOVE(Environment)
  ~Environment() {
    if (prior.isNull()) {
      qunsetenv(name);
    } else {
      qputenv(name, prior);
    }
  }

 private:
  const char* name;
  QByteArray prior;
};

TEST(KeyboardShortcuts, RollbackAndOwnership) {
  QTemporaryDir root;
  ASSERT_TRUE(root.isValid());
  const auto dir = root.filePath("holonight/session-test");
  ASSERT_TRUE(QDir().mkpath(dir));
  ASSERT_TRUE(QFile::setPermissions(dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  Environment runtime("XDG_RUNTIME_DIR", root.path());
  Environment session("HOLONIGHT_SESSION_RUN_DIR", dir);
  Environment path("PATH", dir);
  auto write = [&](const QString& name, const QByteArray& bytes) {
    QFile file(dir + "/" + name);
    ASSERT_TRUE(file.open(QFile::WriteOnly));
    ASSERT_EQ(file.write(bytes), bytes.size());
    ASSERT_TRUE(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  };
  write("sway.conf", "include shortcuts.conf\n");
  write("shortcuts.conf", "previous");
  write("sway", "#!/bin/sh\nexit 1\n");
  QString error;
  EXPECT_FALSE(KeyboardShortcuts::apply("sway", "new", &error));
  EXPECT_EQ(error, "Shortcut validation failed");
  QFile fragment(dir + "/shortcuts.conf");
  ASSERT_TRUE(fragment.open(QFile::ReadOnly));
  EXPECT_EQ(fragment.readAll(), "previous");
  fragment.close();
  write("sway", "#!/bin/sh\nexit 0\n");
  write("swaymsg", "#!/bin/sh\necho '[{\"success\":true}]'\n");
  EXPECT_TRUE(KeyboardShortcuts::apply("sway", "accepted", &error));
  ASSERT_TRUE(fragment.open(QFile::ReadOnly));
  EXPECT_EQ(fragment.readAll(), "accepted");
  fragment.close();
  write("swaymsg", "#!/bin/sh\nif [ -e \"" + dir.toUtf8() +
                       R"(/retried" ]; then echo '[{"success":true}]'; else : > ")" + dir.toUtf8() +
                       "/retried\"; echo '[{\"success\":false}]'; fi\n");
  EXPECT_FALSE(KeyboardShortcuts::apply("sway", "rejected", &error));
  EXPECT_EQ(error, "Shortcut reload failed");
  ASSERT_TRUE(fragment.open(QFile::ReadOnly));
  EXPECT_EQ(fragment.readAll(), "accepted");
  write("hyprland.lua", R"(dofile("shortcuts.lua"))"
                        "\n");
  write("shortcuts.lua", "initial\n");
  write("Hyprland", "#!/bin/sh\nexit 0\n");
  write("hyprctl", R"(#!/bin/sh
if [ "$1" = reload ]; then echo ok; exit 0; fi
read -r content < "$HOLONIGHT_SESSION_RUN_DIR/shortcuts.lua"
case "$content" in
  clean) echo '[]' ;;
  empty) echo '[""]' ;;
  *) echo '["","invalid configuration"]' ;;
esac
)");
  EXPECT_TRUE(KeyboardShortcuts::apply("hyprland", "clean\n", &error));
  EXPECT_TRUE(KeyboardShortcuts::apply("hyprland", "empty\n", &error));
  EXPECT_FALSE(KeyboardShortcuts::apply("hyprland", "bad\n", &error));
  EXPECT_EQ(error, "Shortcut reload failed");
  QFile lua(dir + "/shortcuts.lua");
  ASSERT_TRUE(lua.open(QFile::ReadOnly));
  EXPECT_EQ(lua.readAll(), "empty\n");
  ASSERT_TRUE(QFile::setPermissions(dir, QFile::permissions(dir) | QFile::ReadOther));
  EXPECT_FALSE(KeyboardShortcuts::apply("sway", "unsafe", &error));
  EXPECT_EQ(error, "Unmanaged shortcut directory");
}
}  // namespace
