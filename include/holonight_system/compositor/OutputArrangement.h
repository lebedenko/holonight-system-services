#pragma once

#include <QObject>
#include <QRect>

#include <functional>

struct DesktopOutput {
  QString connector;
  QString description;
  QRect geometry;
  bool operator==(const DesktopOutput&) const = default;
};

struct OutputSnapshot {
  quint32 generation = 0;
  bool busy = false;
  QList<DesktopOutput> outputs;
};

// Optional independent capability. The caller owns the returned QObject.
class OutputArrangement : public QObject {
  Q_OBJECT
 public:
  enum class Result { Rejected, Previewing, Confirmed, Reverted, Cancelled, SaveFailed };
  Q_ENUM(Result)
  using QObject::QObject;
  static OutputArrangement* create(QObject* parent);
  virtual bool available() const = 0;
  virtual OutputSnapshot snapshot() const = 0;
  virtual void preview(quint32 generation, const QList<QPoint>& positions) = 0;
  virtual void confirm(quint32 generation) = 0;
  virtual void revert(quint32 generation) = 0;
  // One reply per request, with an empty connector on older compositors.
  using PointerReply = std::function<void(const QString&)>;
  virtual void requestPointerOutput(PointerReply reply) { reply({}); }
 Q_SIGNALS:
  void changed();
  void result(OutputArrangement::Result status);
};
