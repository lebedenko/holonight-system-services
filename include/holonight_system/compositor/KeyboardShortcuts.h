// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Andrii L <lebeden@gmail.com>
#pragma once

#include <QMap>
#include <QStringList>

namespace KeyboardShortcuts {
struct Binding {
  QString id;
  QString combo;  // A blank combination explicitly disables this action's defaults.
  bool approved = false;
};
struct Projection {
  QString fragment;
  QMap<QString, QString> conflicts;
  bool complete = true;
  // Keys are canonical combinations. An empty value removes a native default.
  QMap<QString, QString> effective;
};

QStringList actions();
QString layoutShortcut(QString session);
bool available(QString session, QString action_id);
QMap<QString, QString> defaults(QString session);
QMap<QString, QString> labwcAction(QString action_id);
// Source is a Sway or Lua entrypoint, Hyprland IPC binds JSON or ":bundled:".
QMap<QString, QString> inspect(QString session, QString source, bool* complete);
Projection render(QString session, QList<Binding> bindings, QString source, QString reserved = {});
// Candidate fragment for the managed personal Lua wrapper. Native ownership is resolved at load time.
QString renderPersonalHyprland(const QList<Binding>& bindings);
// Only accepts wrappers in a private managed session directory.
bool apply(QString session, QString fragment, QString* error);
}  // namespace KeyboardShortcuts
