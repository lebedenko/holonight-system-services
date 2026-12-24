#pragma once

#include <QObject>
#include <QRect>

#include <functional>

struct DisplayMode {
  quint32 id = 0;
  QSize pixels;
  int refreshMilliHz = 0;
  bool preferred = false;
  bool operator==(const DisplayMode&) const = default;
};

struct OutputConfiguration {
  QPoint position;
  quint32 modeId = 0;
  int scale120 = 0;  // Zero preserves the exact compositor value.
  bool enabled = true;
};

struct DesktopOutput {
  QString connector;
  QString description;
  QRect geometry;
  QString identity{};
  QList<DisplayMode> modes{};
  DisplayMode currentMode{};
  float scale = 1;
  quint32 transform = 0;
  bool enabled = true;
  bool operator==(const DesktopOutput&) const = default;
};

struct OutputSnapshot {
  quint32 generation = 0;
  bool busy = false;
  QList<DesktopOutput> outputs;
  bool supportsConfiguration = false;
  bool ownsPreview = false;
  bool supportsEnablement = false;
};

// Optional independent capability. The caller owns the returned QObject.
class OutputArrangement : public QObject {
  Q_OBJECT
 public:
  enum class Result { Rejected, Previewing, Confirmed, Reverted, Cancelled, SaveFailed, HardwareFailed, Degraded };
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
  virtual void previewConfiguration(quint32, const QList<OutputConfiguration>&) { emit result(Result::Rejected); }
 Q_SIGNALS:
  void changed();
  void result(OutputArrangement::Result status);
};
