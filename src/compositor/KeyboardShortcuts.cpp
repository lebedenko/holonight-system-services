// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Andrii L <lebeden@gmail.com>
#include "KeyboardShortcuts.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>
#include <array>
#include <unistd.h>
#include <xkbcommon/xkbcommon.h>

namespace KeyboardShortcuts {
namespace {
using Bindings = QMap<QString, QString>;
bool labwc(const QString& session) { return session == "labwc" || session == "desktop"; }

QString command(const QString& action_id) {
  if (action_id == "app.terminal") {
    return "holonight-shortcut terminal";
  }
  if (action_id == "app.files") {
    return "hn-files";
  }
  if (action_id == "app.settings") {
    return "holonight-settings";
  }
  static const QRegularExpression userAction(R"(\A(?:app|custom)\.[a-zA-Z0-9_.-]+\z)");
  if (userAction.match(action_id).hasMatch()) {
    return "holonight-shortcut dispatch " + action_id;
  }
  if (action_id == "shell.sidebar") {
    return "holonight-shell --open-sidebar";
  }
  if (action_id.startsWith("shell.") && actions().contains(action_id)) {
    return "holonight-shell --toggle-" + action_id.mid(6);
  }
  return {};
}

QString workspaceDispatcher(const QString& action_id, bool sway, const QString& last) {
  if (action_id.startsWith("workspace.activate.")) {
    return sway ? "workspace number " + last : "hl.dsp.focus({ workspace = " + last + " })";
  }
  if (action_id.startsWith("workspace.move-window.")) {
    return sway ? "move container to workspace number " + last : "hl.dsp.window.move({ workspace = " + last + " })";
  }
  if (action_id == "workspace.next") {
    return sway ? "workspace next" : "hl.dsp.focus({ workspace = \"e+1\" })";
  }
  if (action_id == "workspace.previous") {
    return sway ? "workspace prev" : "hl.dsp.focus({ workspace = \"e-1\" })";
  }
  return {};
}

QString dispatcher(const QString& action_id, bool sway) {
  const QString exec = command(action_id);
  if (!exec.isEmpty()) {
    return sway ? "exec " + exec : "hl.dsp.exec_cmd(\"" + exec + "\")";
  }
  if (!actions().contains(action_id)) {
    return {};
  }
  if (action_id == "window.close") {
    return sway ? "kill" : "hl.dsp.window.close()";
  }
  if (action_id == "window.fullscreen") {
    return sway ? "fullscreen toggle" : "hl.dsp.window.fullscreen()";
  }
  if (action_id == "window.maximize" && !sway) {
    return R"(hl.dsp.window.fullscreen({ mode = "maximized" }))";
  }
  if (action_id == "window.previous" && !sway) {
    return "hl.dsp.window.cycle_next({ prev = true })";
  }
  if (action_id == "window.next" && !sway) {
    return "hl.dsp.window.cycle_next()";
  }
  const QString last = action_id.section('.', -1);
  if (action_id.startsWith("window.focus.")) {
    return sway ? "focus " + last : "hl.dsp.focus({ direction = \"" + last + "\" })";
  }
  return workspaceDispatcher(action_id, sway, last);
}

QString symbol(xkb_keysym_t sym) {
  std::array<char, 128> name{};
  if (sym == XKB_KEY_NoSymbol || xkb_keysym_get_name(xkb_keysym_to_lower(sym), name.data(), name.size()) <= 0) {
    return {};
  }
  return QString::fromLatin1(name.data());
}

// The recorder identifies physical keys by their unshifted US position.
const QMap<int, QString>& positions() {
  static const auto table = [] {
    QMap<int, QString> keys;
    auto* context = xkb_context_new(XKB_CONTEXT_NO_ENVIRONMENT_NAMES);
    if (!context) {
      return keys;
    }
    const xkb_rule_names names{
        .rules = "evdev",
        .model = "pc105",
        .layout = "us",
        .variant = nullptr,
        .options = nullptr,
    };
    auto* map = xkb_keymap_new_from_names(context, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    if (map) {
      xkb_keymap_key_for_each(
          map,
          [](xkb_keymap* map, xkb_keycode_t code, void* data) {
            const xkb_keysym_t* syms = nullptr;
            if (xkb_keymap_key_get_syms_by_level(map, code, 0, 0, &syms) == 1) {
              static_cast<QMap<int, QString>*>(data)->insert(static_cast<int>(code), symbol(*syms));
            }
          },
          &keys);
      xkb_keymap_unref(map);
    }
    xkb_context_unref(context);
    return keys;
  }();
  return table;
}

QString canonical(QString combo, bool numeric = false) {
  auto parts = combo.remove(' ').split('+');
  QString key = parts.takeLast();
  if (numeric || key.startsWith("code:")) {
    key = positions().value(key.section(':', -1).toInt());
  } else {
    key = symbol(xkb_keysym_from_name(key.toLatin1().constData(), XKB_KEYSYM_CASE_INSENSITIVE));
  }
  if (key.isEmpty()) {
    return {};
  }
  QSet<QString> mods;
  for (const auto& part : parts) {
    const auto mod = part.toLower();
    if (mod == "super" || mod == "mod4" || mod == "logo") {
      mods.insert("Super");
    } else if (mod == "ctrl" || mod == "control") {
      mods.insert("Ctrl");
    } else if (mod == "alt" || mod == "mod1") {
      mods.insert("Alt");
    } else if (mod == "shift") {
      mods.insert("Shift");
    } else {
      return {};
    }
  }
  QString result;
  for (const auto* mod : {"Super", "Ctrl", "Alt", "Shift"}) {
    if (mods.contains(mod)) {
      result += QString(mod) + "+";
    }
  }
  return result + key;
}

QString nativeKey(const QString& combo, bool sway, bool physical) {
  QStringList parts = combo.split('+');
  QString key = parts.takeLast();
  const int code = positions().key(key);
  if (physical && code != 0) {
    key = (sway ? "" : "code:") + QString::number(code);
  }
  for (auto& mod : parts) {
    if (sway && mod == "Super") {
      mod = "Mod4";
    }
    if (sway && mod == "Alt") {
      mod = "Mod1";
    }
    if (sway && mod == "Ctrl") {
      mod = "Control";
    }
    if (!sway) {
      mod = mod.toUpper();
    }
  }
  parts.append(key);
  return parts.join(sway ? "+" : " + ");
}

}  // namespace

QStringList actions() {
  static const auto catalog = [] {
    QStringList result{
        "shell.launcher",        "shell.clipboard",   "shell.workspace-overview",
        "shell.window-overview", "shell.sidebar",     "app.files",
        "app.settings",          "window.close",      "window.minimize",
        "window.maximize",       "window.fullscreen", "window.next",
        "window.previous",       "window.focus.left", "window.focus.right",
        "window.focus.up",       "window.focus.down", "window.show-desktop",
        "workspace.previous",    "workspace.next",    "app.terminal",
    };
    for (int i = 1; i <= 10; ++i) {
      result << "workspace.activate." + QString::number(i) << "workspace.move-window." + QString::number(i);
    }
    return result;
  }();
  return catalog;
}

// NOLINTNEXTLINE(performance-unnecessary-value-param)  // Preserve the public by-value signature.
Bindings labwcAction(QString action_id) {
  const auto exec = command(action_id);
  if (!exec.isEmpty()) {
    return {{"name", "Execute"}, {"command", exec}};
  }
  if (!actions().contains(action_id)) {
    return {};
  }
  static const Bindings native{
      {"window.close", "Close"},
      {"window.minimize", "Iconify"},
      {"window.maximize", "ToggleMaximize"},
      {"window.fullscreen", "ToggleFullscreen"},
      {"window.next", "NextWindow"},
      {"window.previous", "PreviousWindow"},
      {"window.show-desktop", "ToggleShowDesktop"},
  };
  if (native.contains(action_id)) {
    return {{"name", native.value(action_id)}};
  }
  if (!action_id.startsWith("workspace.")) {
    return {};
  }
  auto target = action_id.section('.', -1);
  if (target == "previous") {
    target = "left";
  }
  if (target == "next") {
    target = "right";
  }
  return {{"name", action_id.startsWith("workspace.move-window.") ? "SendToDesktop" : "GoToDesktop"}, {"to", target}};
}

// NOLINTNEXTLINE(performance-unnecessary-value-param)  // Preserve the public by-value signature.
bool available(QString session, QString action_id) {
  if (labwc(session)) {
    return !labwcAction(action_id).isEmpty();
  }
  return (session == "hyprland" || session == "sway") && !dispatcher(action_id, session == "sway").isEmpty();
}

// NOLINTNEXTLINE(performance-unnecessary-value-param)  // Preserve the public by-value signature.
Bindings defaults(QString session) {
  if (labwc(session)) {
    return {
        {"Alt+Tab", "window.next"},
        {"Alt+Shift+Tab", "window.previous"},
        {"Super+Return", "app.terminal"},
        {"Alt+F4", "window.close"},
        {"Super+a", "window.maximize"},
        {"Super+d", "window.show-desktop"},
        {"Super+Left", "SnapToEdge left"},
        {"Super+Right", "SnapToEdge right"},
        {"Super+Up", "SnapToEdge up"},
        {"Super+Down", "SnapToEdge down"},
        {"Alt+space", "ShowMenu"},
        {"XF86AudioLowerVolume", "LowerVolume"},
        {"XF86AudioRaiseVolume", "RaiseVolume"},
        {"XF86AudioMute", "Mute"},
        {"XF86MonBrightnessUp", "BrightnessUp"},
        {"XF86MonBrightnessDown", "BrightnessDown"},
    };
  }
  if (session != "sway" && session != "hyprland") {
    return {};
  }
  Bindings result{
      {session == "sway" ? "Super+Shift+q" : "Super+c", "window.close"},
      {"Super+Shift+Tab", "shell.workspace-overview"},
      {"Super+e", "app.files"},
  };
  if (session == "hyprland") {
    result["Super+Return"] = "app.terminal";
  }
  for (QString dir : {"Left", "Right", "Up", "Down"}) {
    result["Super+" + dir] = "window.focus." + dir.toLower();
  }
  for (int i = 1; i <= 10; ++i) {
    result["Super+" + QString::number(i % 10)] = "workspace.activate." + QString::number(i);
    result["Super+Shift+" + QString::number(i % 10)] = "workspace.move-window." + QString::number(i);
  }
  return result;
}

// NOLINTNEXTLINE(performance-unnecessary-value-param)  // Preserve the public by-value signature.
QString layoutShortcut(QString session) {
  auto options = qEnvironmentVariable("XKB_DEFAULT_OPTIONS").split(',');
  if (session == "desktop") {
    QFile file(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/holonight/keyboard.ini");
    if (file.open(QIODevice::ReadOnly)) {
      while (!file.atEnd()) {
        const auto line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.startsWith("shortcut=")) {
          options = {line.mid(9)};
        }
      }
    } else if (!options.join(',').contains("grp:")) {
      {
        options.append("grp:win_space_toggle");
      }
    }
  }
  return options.contains("grp:win_space_toggle") ? QStringLiteral("Super+space") : QString{};
}

namespace {
struct Inventory {
  Bindings bound;
  QSet<QString> physical;
  QSet<QString> ambiguous;
  bool terminal_default = false;
  bool complete = true;
  void add(const QString& combo, const QString& action, bool code) {
    if (combo.isEmpty()) {
      complete = false;
      return;
    }
    if (bound.contains(combo)) {
      ambiguous.insert(combo);
    }
    bound[combo] = action;
    if (code) {
      physical.insert(combo);
    }
  }
};

QString modifiers(int mask) {
  QString mods;
  if ((mask & 64) != 0) {
    mods += "Super+";
  }
  if ((mask & 4) != 0) {
    mods += "Ctrl+";
  }
  if ((mask & 8) != 0) {
    mods += "Alt+";
  }
  if ((mask & 1) != 0) {
    mods += "Shift+";
  }
  return mods;
}

bool unsafeHyprlandBinding(const QJsonObject& obj) {
  bool unsafe =
      !obj["submap"].toString().isEmpty() || !obj["devices"].toArray().isEmpty() || !obj["device"].toString().isEmpty();
  for (const auto* flag : {
           "release",
           "locked",
           "repeat",
           "repeating",
           "non_consuming",
           "transparent",
           "ignore_mods",
           "dont_inhibit",
           "long_press",
           "submap_universal",
           "click",
           "drag",
           "allow_input_capture",
           "mouse",
           "catchall",
           "catch_all",
           "longPress",
           "auto_consuming",
       }) {
    unsafe |= obj[flag].toBool() || obj[flag].toString() == "true";
  }
  return unsafe;
}

Inventory hyprlandInventory(const QString& source) {
  Inventory found;
  const auto doc = QJsonDocument::fromJson(source.toUtf8());
  found.complete = doc.isArray();
  for (const auto& value : doc.array()) {
    const auto obj = value.toObject();
    if (!obj["enabled"].toBool(true)) {
      continue;
    }
    const auto description = obj.value("description").toString();
    const bool managed = description.startsWith("HoloNight managed: ");
    const bool replacedTerminal = managed && description.endsWith(" [terminal]");
    if (managed && !replacedTerminal && !description.endsWith(" [symbol]") && !description.endsWith(" [code]")) {
      continue;
    }
    const int mask = obj.value("modmask").toInt(-1);
    if ((mask & ~77) != 0) {
      found.complete = false;
      continue;
    }
    const auto mods = modifiers(mask);
    const int code = obj.value("keycode").toInt();
    auto action = obj.value("description").toString();
    if (action.isEmpty()) {
      action = obj.value("dispatcher").toString("native");
    }
    // A description that merely resembles the action ID is still a personal binding.
    if (action == "app.terminal") {
      action = "native";
    }
    const auto combo = canonical(mods + (code != 0 ? QString::number(code) : obj.value("key").toString()), code != 0);
    // The replaced native bind is hidden from IPC until the next reload.
    // Preserve its kind so later saves can issue the same matching unbind.
    if (managed && !replacedTerminal) {
      found.add(combo, "native", description.endsWith(" [code]"));
      continue;
    }
    if (combo == "Super+Return" &&
        (replacedTerminal || (code == 0 && description == "HoloNight default: app.terminal"))) {
      found.terminal_default = true;
      action = "app.terminal";
    }
    found.add(combo, action, code != 0);
    if (unsafeHyprlandBinding(obj)) {
      found.complete = false;
      found.ambiguous.insert(combo);
    }
  }
  return found;
}

void inspectSwayBinding(Inventory& found, const QString& line, const Bindings& variables) {
  static const QRegularExpression bind(R"(^(un)?bind(sym|code) ((?:--\S+ )*)(\S+)(?: (.*))?$)");
  const auto match = bind.match(line);
  if (!match.hasMatch()) {
    if (line.startsWith("include ") || line.contains("bind") || line.contains('$') || line.contains('{')) {
      found.complete = false;
    }
    return;
  }
  auto parts = match.captured(4).split('+');
  for (auto& part : parts) {
    part = variables.value(part, part);
  }
  const bool code = match.captured(2) == "code";
  const auto combo = canonical(parts.join('+'), code);
  if (!match.captured(3).isEmpty()) {
    // A generic unbind cannot safely replace device, release or lock-specific binds.
    found.complete = false;
    found.ambiguous.insert(combo);
    found.add(combo, match.captured(5), code);
    return;
  }
  if (!match.captured(1).isEmpty()) {
    found.bound.remove(combo);
    found.physical.remove(combo);
    return;
  }
  found.add(combo, match.captured(5), code);
}

Inventory inventory(const QString& session, const QString& source) {
  if (labwc(session) || source == ":bundled:") {
    return {.bound = defaults(session)};
  }
  Inventory found;
  if (session == "hyprland" && source.trimmed().startsWith('[')) {
    return hyprlandInventory(source);
  }
  static const QRegularExpression lua(R"re(^hl\.bind\(\s*["']([^"']+)["']\s*,\s*(.+)\)$)re");
  static const QRegularExpression variable(R"(^set (\$\w+) (\w+)$)");
  Bindings variables;
  qsizetype modeDepth = 0;
  for (const QString& raw : source.split('\n')) {
    const auto line = raw.simplified();
    if (line.isEmpty()) {
      continue;
    }
    if (session == "hyprland") {
      // Lua can register additional bindings in arbitrary code and modules.
      found.complete = false;
      const auto match = lua.match(line);
      if (match.hasMatch()) {
        found.add(canonical(match.captured(1)), match.captured(2), match.captured(1).contains("code:"));
      }
      continue;
    }
    if (line.startsWith('#')) {
      continue;
    }
    if (modeDepth != 0 || line.startsWith("mode ")) {
      found.complete = false;
      modeDepth += line.count('{') - line.count('}');
      continue;
    }
    const auto set = variable.match(line);
    if (set.hasMatch()) {
      variables[set.captured(1)] = set.captured(2);
      continue;
    }
    inspectSwayBinding(found, line, variables);
  }
  return found;
}

void clearDefaults(Projection& projection, const Inventory& native, const QString& session,
                   const QList<Binding>& bindings) {
  QSet<QString> changed;
  for (const auto& binding : bindings) {
    if (available(session, binding.id)) {
      changed.insert(binding.id);
    }
  }
  for (auto it = native.bound.begin(); it != native.bound.end(); ++it) {
    if (changed.contains(it.value())) {
      projection.effective.insert(it.key(), {});
    }
  }
}

void resolveBindings(Projection& projection, const Inventory& native, const QString& session,
                     const QList<Binding>& bindings, const QString& reserved, bool bundled) {
  for (const auto& binding : bindings) {
    if (binding.combo.isEmpty()) {
      continue;
    }
    const QString combo = canonical(binding.combo);
    const auto previous = native.bound.value(combo);
    const bool recognized = bundled || (native.terminal_default && combo == "Super+Return");
    if (combo.isEmpty() || !available(session, binding.id)) {
      projection.conflicts[binding.combo] = "unsupported";
    } else if (combo == reserved) {
      projection.conflicts[combo] = "keyboard.layout";
    } else if (native.ambiguous.contains(combo)) {
      projection.conflicts[combo] = "ambiguous";
    } else if (!previous.isEmpty() && (!recognized || previous != binding.id) && !binding.approved) {
      projection.conflicts[combo] = previous;
    } else if (!projection.effective.value(combo).isEmpty()) {
      projection.conflicts[combo] = "duplicate";
    } else {
      projection.effective[combo] = binding.id;
    }
  }
}

void renderFragment(Projection& projection, const Inventory& native, bool bundled, bool sway) {
  for (auto it = projection.effective.cbegin(); it != projection.effective.cend(); ++it) {
    const auto& combo = it.key();
    QString replaced;
    if (native.bound.contains(combo)) {
      const bool physical = native.physical.contains(combo);
      if (!bundled) {
        replaced = physical ? " [code]" : " [symbol]";
      }
      auto key = nativeKey(combo, sway, physical);
      projection.fragment +=
          sway ? (physical ? "unbindcode " : "unbindsym ") + key + "\n" : "hl.unbind(\"" + key + "\")\n";
    }
    if (it.value().isEmpty()) {
      continue;
    }
    const bool physical = positions().key(combo.section('+', -1)) > 0;
    auto key = nativeKey(combo, sway, physical);
    auto action = dispatcher(it.value(), sway);
    projection.fragment += sway ? (physical ? "bindcode " : "bindsym ") + key + " " + action + "\n"
                                : "hl.bind(\"" + key + "\", " + action +
                                      ", { description = \"HoloNight managed: " + it.value() + replaced + "\" })\n";
  }
}
}  // namespace

// NOLINTNEXTLINE(performance-unnecessary-value-param)  // Preserve the public by-value signature.
Bindings inspect(QString session, QString source, bool* complete) {
  auto found = inventory(session, source);
  if (complete != nullptr) {
    *complete = found.complete;
  }
  return found.bound;
}

// NOLINTNEXTLINE(performance-unnecessary-value-param)  // Preserve the public by-value signature.
Projection render(QString session, QList<Binding> bindings, QString source, QString reserved) {
  const auto native = inventory(session, source);
  const bool bundled = labwc(session) || source == ":bundled:";
  Projection projection;
  projection.complete = native.complete;
  if (reserved.isEmpty()) {
    reserved = layoutShortcut(session);
  }
  if (source.contains("grp:win_space_toggle")) {
    reserved = "Super+space";
  }
  if (bundled) {
    clearDefaults(projection, native, session, bindings);
  }
  resolveBindings(projection, native, session, bindings, reserved, bundled);
  if (labwc(session)) {
    // Shadow the terminal inherited through <default/> unless already overridden or cleared.
    if (!projection.effective.contains("Super+Return")) {
      projection.effective["Super+Return"] = "app.terminal";
    }
    return projection;
  }
  renderFragment(projection, native, bundled, session == "sway");
  return projection;
}

QString renderPersonalHyprland(const QList<Binding>& bindings) {
  QString fragment = "return {\n";
  if (std::ranges::none_of(bindings, [](const Binding& binding) { return binding.id == "app.terminal"; })) {
    fragment += "  terminalDefault = " + dispatcher("app.terminal", false) + ",\n";
  }
  QSet<QString> seen;
  const auto reserved = layoutShortcut("hyprland");
  for (const auto& binding : bindings) {
    const auto combo = canonical(binding.combo);
    const auto action = dispatcher(binding.id, false);
    if (combo.isEmpty() || combo == reserved || action.isEmpty() || seen.contains(combo)) {
      continue;
    }
    seen.insert(combo);
    const auto key = combo.section('+', -1);
    const int code = positions().key(key);
    const int mask = (combo.contains("Super+") ? 64 : 0) | (combo.contains("Ctrl+") ? 4 : 0) |
                     (combo.contains("Alt+") ? 8 : 0) | (combo.contains("Shift+") ? 1 : 0);
    fragment += QStringLiteral(R"(  { combo = "%1", mask = %2, key = "%3", code = %4, keys = "%5", )"
                               R"(id = "%6", dispatch = %7, approved = %8 },)"
                               "\n")
                    .arg(combo, QString::number(mask), key.toLower(), QString::number(code),
                         nativeKey(combo, false, code != 0), binding.id, action, binding.approved ? "true" : "false");
  }
  return fragment + "}\n";
}

namespace {
bool run(const QString& program, const QStringList& args, QByteArray* output = nullptr) {
  QProcess process;
  if (program == "sway") {
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("WLR_BACKENDS", "headless");
    env.insert("WLR_RENDERER", "pixman");
    process.setProcessEnvironment(env);
  }
  process.start(program, args);
  if (!process.waitForFinished(4000) || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
    return false;
  }
  if (output != nullptr) {
    *output = process.readAllStandardOutput().trimmed();
  }
  return true;
}

bool reload(bool sway) {
  QByteArray result;
  if (sway) {
    return run("swaymsg", {"-r", "reload"}, &result) &&
           QJsonDocument::fromJson(result).array().at(0).toObject()["success"].toBool();
  }
  if (!run("hyprctl", {"reload"}, &result) || result != "ok" || !run("hyprctl", {"-j", "configerrors"}, &result)) {
    return false;
  }
  const auto errors = QJsonDocument::fromJson(result);
  // Hyprland also reports a clean reload as a single empty diagnostic.
  if (!errors.isArray()) {
    return false;
  }
  return std::ranges::all_of(errors.array(), [](const auto& diagnostic) {
    return diagnostic.isString() && diagnostic.toString().trimmed().isEmpty();
  });
}
}  // namespace

// NOLINTNEXTLINE(performance-unnecessary-value-param)  // Preserve the public by-value signature.
bool apply(QString session, QString fragment, QString* error) {
  auto fail = [&](const QString& reason) {
    if (error != nullptr) {
      *error = reason;
    }
    return false;
  };
  const bool sway = session == "sway";
  const QString path = qEnvironmentVariable("HOLONIGHT_SESSION_RUN_DIR");
  const auto root = qEnvironmentVariable("XDG_RUNTIME_DIR");
  const QFileInfo dir(path);
  if ((!sway && session != "hyprland") || root.isEmpty() || !dir.isAbsolute() || !dir.isDir() ||
      dir.canonicalFilePath() != path || dir.absolutePath() != root + "/holonight" ||
      !dir.fileName().startsWith("session-") || dir.ownerId() != getuid() ||
      dir.permissions().testAnyFlags(QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup | QFile::ReadOther |
                                     QFile::WriteOther | QFile::ExeOther)) {
    return fail("Unmanaged shortcut directory");
  }
  QLockFile lock(path + "/shortcuts.lock");
  if (!lock.tryLock(1000)) {
    return fail("Shortcut update in progress");
  }
  QFile wrapper(path + (sway ? "/sway.conf" : "/hyprland.lua"));
  QFile current(path + (sway ? "/shortcuts.conf" : "/shortcuts.lua"));
  for (auto* file : {&wrapper, &current}) {
    const QFileInfo info(*file);
    if (info.isSymLink() || !info.isFile() || info.ownerId() != getuid() || !file->open(QIODevice::ReadOnly)) {
      return fail("Unmanaged shortcut file");
    }
  }
  const auto config = wrapper.readAll();
  if (!config.contains(sway ? "include shortcuts.conf\n" : "shortcuts.lua\")\n")) {
    return fail("Inactive shortcut wrapper");
  }
  const auto previous = current.readAll();
  if (current.error() != QFile::NoError) {
    return fail("Cannot read shortcut fragment");
  }
  auto write = [&](const QByteArray& bytes) {
    QSaveFile file(current.fileName());
    return file.open(QFile::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
  };
  if (!write(fragment.toUtf8())) {
    return fail("Cannot update shortcut fragment");
  }
  const bool valid = sway ? run("sway", {"--validate", "--config", wrapper.fileName()})
                          : run("Hyprland", {"--verify-config", "--config", wrapper.fileName()});
  if (valid && reload(sway)) {
    return true;
  }
  if (!write(previous) || (valid && !reload(sway))) {
    return fail("Shortcut rollback failed");
  }
  return fail(valid ? "Shortcut reload failed" : "Shortcut validation failed");
}
}  // namespace KeyboardShortcuts
