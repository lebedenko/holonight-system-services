#pragma once

#include <QObject>
#include <QStringList>

struct KeyboardConfiguration {
  quint32 generation = 0;
  QStringList layouts;
  QStringList variants;
  quint32 initial = 0;
  QString shortcut;
  QString scope;
  bool operator==(const KeyboardConfiguration&) const = default;
};

class KeyboardLayout : public QObject {
  Q_OBJECT
 public:
  using QObject::QObject;
  enum class Result { Success, Invalid, Persistence, Stale, Denied, Failed };
  Q_ENUM(Result)
  static KeyboardLayout* create(QObject* parent);
  virtual KeyboardConfiguration snapshot() const = 0;
  virtual void apply(const KeyboardConfiguration& config) = 0;
  // Runtime selection uses the group name from the observed XKB keymap.
  virtual bool canSelect() const { return false; }
  virtual void selectLayout(quint32 generation, quint32 index, const QString& name) {
    Q_UNUSED(generation)
    Q_UNUSED(index)
    Q_UNUSED(name)
    emit result(Result::Denied);
  }
 signals:
  void changed();
  void result(Result status);
};
