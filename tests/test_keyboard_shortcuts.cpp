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
  for (auto session : {"desktop", "labwc"}) {
    const auto p = render(session, {{"window.close", "Super+z"}, {"window.close", "Ctrl+z"}, {"window.next", {}}}, "");
    EXPECT_EQ(p.effective.size(), 5);
    EXPECT_EQ(p.effective.value("Super+z"), "window.close");
    EXPECT_TRUE(p.effective.value("Alt+F4").isEmpty());
    EXPECT_TRUE(p.effective.value("Alt+Tab").isEmpty());
    EXPECT_EQ(render(session, {{"shell.launcher", "Super+d"}}, "").conflicts.value("Super+d"), "window.show-desktop");
    EXPECT_TRUE(render(session, {{"shell.launcher", "Super+d", true}}, "").conflicts.isEmpty());
  }
  EXPECT_EQ(render("sway", {{"window.close", {}}}, ":bundled:").fragment, "unbindsym Mod4+Shift+q\n");
  EXPECT_TRUE(render("sway", {}, ":bundled:").fragment.isEmpty());
}

TEST(KeyboardShortcuts, TerminalDefaultsAndOverrides) {
  for (auto session : {"desktop", "labwc", "hyprland"}) {
    EXPECT_EQ(defaults(session).value("Super+Return"), "app.terminal");
    EXPECT_EQ(render(session, {{"app.files", "Super+Return"}}, ":bundled:").conflicts.value("Super+Return"),
              "app.terminal");
    auto moved = render(session, {{"app.terminal", "Super+t"}, {"app.terminal", "Ctrl+t"}}, ":bundled:");
    EXPECT_EQ(moved.effective.value("Super+t"), "app.terminal");
    EXPECT_EQ(moved.effective.value("Ctrl+t"), "app.terminal");
    EXPECT_TRUE(moved.effective.contains("Super+Return"));
    EXPECT_TRUE(moved.effective["Super+Return"].isEmpty());
  }
  EXPECT_FALSE(defaults("sway").contains("Super+Return"));
  EXPECT_TRUE(
      render("sway", {{"app.terminal", "Super+t"}}, ":bundled:").fragment.contains("exec holonight-shortcut terminal"));
  EXPECT_TRUE(renderPersonalHyprland({}).contains("terminalDefault"));
  EXPECT_FALSE(renderPersonalHyprland({{"app.terminal", {}}}).contains("terminalDefault"));
  const QString marked = R"([{"key":"Return","modmask":64,"description":"HoloNight default: app.terminal"}])";
  const QString replaced =
      R"([{"keycode":36,"modmask":64,"description":"HoloNight managed: app.terminal [terminal]"}])";
  EXPECT_EQ(inspect("hyprland", replaced, nullptr).value("Super+Return"), "app.terminal");
  const QString personal = R"([{"key":"Return","modmask":64,"description":"app.terminal"}])";
  EXPECT_TRUE(render("hyprland", {{"app.terminal", "Super+Return"}}, personal).conflicts.contains("Super+Return"));
  EXPECT_EQ(inspect("hyprland", marked, nullptr).value("Super+Return"), "app.terminal");
  EXPECT_TRUE(render("hyprland", {{"app.terminal", "Super+Return"}}, marked).conflicts.isEmpty());
}

TEST(KeyboardShortcuts, PersonalSwayBindingsAndPartialInspection) {
  const QString native = "set $mod Mod4\nbindsym Shift+$mod+E exec example\nbindcode Mod4+40 kill\ninclude other\n";
  const auto p = render("sway", {{"shell.launcher", "Super+Shift+e"}, {"shell.sidebar", "Super+d"}}, native);
  EXPECT_FALSE(p.complete);
  EXPECT_EQ(p.conflicts.value("Super+Shift+e"), "exec example");
  EXPECT_EQ(p.conflicts.value("Super+d"), "kill");
  EXPECT_TRUE(p.fragment.isEmpty());
  EXPECT_EQ(render("sway", {{"shell.sidebar", "Super+d", true}}, native).fragment,
            "unbindcode Mod4+40\nbindcode Mod4+40 exec holonight-shell --open-sidebar\n");
}

TEST(KeyboardShortcuts, IpcAndLuaInspection) {
  const QString ipc =
      R"([{"modmask":64,"key":"E","dispatcher":"exec"},{"modmask":64,"keycode":40,"description":"HoloNight managed: shell.sidebar"}])";
  const auto p = render("hyprland", {{"custom.example", "Super+d"}, {"shell.sidebar", "Super+e"}}, ipc);
  EXPECT_TRUE(p.complete);
  EXPECT_EQ(p.conflicts.value("Super+e"), "exec");
  EXPECT_TRUE(p.fragment.contains("SUPER + code:40"));
  EXPECT_TRUE(p.fragment.contains("holonight-shortcut dispatch custom.example"));
  const auto lua = render("hyprland", {{"shell.sidebar", "Super+e"}}, "hl.bind(\"SUPER + E\", fn)\nrequire('other')");
  EXPECT_FALSE(lua.complete);
  EXPECT_TRUE(lua.fragment.isEmpty());
}

TEST(KeyboardShortcuts, DeviceBindingsAreNeverReplacedByAGenericUnbind) {
  const auto p = render("sway", {{"shell.launcher", "Super+d", true}},
                        "bindsym --input-device=keyboard --release Mod4+d exec other\n");
  EXPECT_FALSE(p.complete);
  EXPECT_EQ(p.conflicts.value("Super+d"), "ambiguous");
  EXPECT_TRUE(p.fragment.isEmpty());
}

TEST(KeyboardShortcuts, PersonalCandidatesUseCanonicalPositionsAndExplicitApproval) {
  const auto fragment = renderPersonalHyprland({{"shell.launcher", "Shift+Mod4+V", true},
                                                {"app.files", "Super+Shift+v"},
                                                {"window.close", "Control+Super+Q"},
                                                {"custom.bad;id", "Super+f"}});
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
  const auto p = render("hyprland",
                        {{"shell.launcher", "Super+v", true},
                         {"app.files", "Super+e", true},
                         {"window.close", "Super+q"},
                         {"window.maximize", "Super+f", true}},
                        ipc);
  EXPECT_FALSE(p.complete);
  EXPECT_EQ(p.conflicts.size(), 3);
  EXPECT_EQ(p.effective.value("Super+q"), "window.close");
}

TEST(KeyboardShortcuts, RepeatedApprovalRestoresTheMatchingHyprlandUnbind) {
  const auto p = render("hyprland", {{"shell.launcher", "Super+d", true}},
                        R"([{"modmask":64,"keycode":40,"description":"HoloNight managed: shell.launcher [symbol]"}])");
  EXPECT_TRUE(p.fragment.contains(R"x(hl.unbind("SUPER + d"))x"));
  EXPECT_TRUE(p.fragment.contains("HoloNight managed: shell.launcher [symbol]"));
}

TEST(KeyboardShortcuts, ProtectsLayoutAndRefusesSyntaxInjection) {
  for (auto session : {"desktop", "labwc", "sway", "hyprland"}) {
    const auto p = render(session,
                          {{"custom.a;exit", "Ctrl+e"},
                           {"shell.sidebar", "Ctrl+e\nexec injected"},
                           {"shell.launcher", "Super+space", true}},
                          ":bundled:", "Super+space");
    EXPECT_EQ(p.conflicts.size(), 3);
    EXPECT_TRUE(p.fragment.isEmpty());
    EXPECT_EQ(p.effective, render(session, {}, ":bundled:").effective);
  }
}

class Environment {
 public:
  explicit Environment(const char* name, QString value) : name(name), prior(qgetenv(name)) {
    qputenv(name, value.toUtf8());
  }
  ~Environment() {
    if (prior.isNull())
      qunsetenv(name);
    else
      qputenv(name, prior);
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
  Environment runtime("XDG_RUNTIME_DIR", root.path()), session("HOLONIGHT_SESSION_RUN_DIR", dir), path("PATH", dir);
  auto write = [&](const QString& name, const QByteArray& bytes) {
    QFile f(dir + "/" + name);
    ASSERT_TRUE(f.open(QFile::WriteOnly));
    ASSERT_EQ(f.write(bytes), bytes.size());
    ASSERT_TRUE(f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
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
                       "/retried\" ]; then echo '[{\"success\":true}]'; else : > \"" + dir.toUtf8() +
                       "/retried\"; echo '[{\"success\":false}]'; fi\n");
  EXPECT_FALSE(KeyboardShortcuts::apply("sway", "rejected", &error));
  EXPECT_EQ(error, "Shortcut reload failed");
  ASSERT_TRUE(fragment.open(QFile::ReadOnly));
  EXPECT_EQ(fragment.readAll(), "accepted");
  write("hyprland.lua", "dofile(\"shortcuts.lua\")\n");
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
