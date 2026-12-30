#include "PulseAudioBackend.h"

#include "PulseAudioSystem.h"

#include <QLoggingCategory>
#include <QMetaObject>
#include <QSet>
#include <QString>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <list>
#include <pulse/pulseaudio.h>
#include <tuple>

namespace HoloNight::System {

Q_LOGGING_CATEGORY(lcAudioBackend, "holonight.audio.backend")

static constexpr uint32_t kVolumeNorm = PA_VOLUME_NORM;

static int clampPercent(int percent) { return std::clamp(percent, 0, 100); }

static uint32_t volumeFromPercent(int percent) {
  const int clamped = clampPercent(percent);
  return static_cast<uint32_t>(((static_cast<uint64_t>(clamped) * kVolumeNorm) + 50) / 100);
}

static uint8_t volumeToPercent(uint32_t raw) {
  const auto pct = static_cast<int>(((static_cast<uint64_t>(raw) * 100) + (kVolumeNorm / 2)) / kVolumeNorm);
  return static_cast<uint8_t>(clampPercent(pct));
}

static PulseAudioSystem* s_pa_system = nullptr;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)
static RealPulseAudioSystem s_real_pa_system;    // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

static const std::vector<int> kDefaultReconnectBackoffMs = {1000, 2000, 4000, 8000, 16000, 30000};
static std::vector<int> s_reconnect_backoff_ms =  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)
    kDefaultReconnectBackoffMs;

static PulseAudioSystem* pulseSystem() { return s_pa_system != nullptr ? s_pa_system : &s_real_pa_system; }

static bool looksLikeDigitalOutput(const QString& form_factor, const QString& device_name,
                                   const QString& active_port_name) {
  return form_factor == QStringLiteral("hdmi") || device_name.contains(QStringLiteral("hdmi"), Qt::CaseInsensitive) ||
         device_name.contains(QStringLiteral("spdif"), Qt::CaseInsensitive) ||
         device_name.contains(QStringLiteral("iec958"), Qt::CaseInsensitive) ||
         active_port_name.contains(QStringLiteral("hdmi"), Qt::CaseInsensitive) ||
         active_port_name.contains(QStringLiteral("spdif"), Qt::CaseInsensitive) ||
         active_port_name.contains(QStringLiteral("iec958"), Qt::CaseInsensitive);
}

QString classifyBusType(const pa_proplist* proplist, const QString& device_name, const QString& active_port_name) {
  const char* form_factor = proplist != nullptr ? pa_proplist_gets(proplist, PA_PROP_DEVICE_FORM_FACTOR) : nullptr;
  const QString form_factor_str = QString::fromUtf8(form_factor != nullptr ? form_factor : "");
  if (looksLikeDigitalOutput(form_factor_str, device_name, active_port_name)) {
    return QStringLiteral("Digital");
  }

  const char* bus = proplist != nullptr ? pa_proplist_gets(proplist, PA_PROP_DEVICE_BUS) : nullptr;
  const QString bus_str = QString::fromUtf8(bus != nullptr ? bus : "");
  if (bus_str == QStringLiteral("bluetooth")) {
    return QStringLiteral("Bluetooth");
  }
  if (bus_str == QStringLiteral("usb")) {
    return QStringLiteral("USB");
  }
  if (!bus_str.isEmpty()) {
    return QStringLiteral("Analog");
  }
  return QStringLiteral("Unknown");
}

static QString iconNameFromProplist(const pa_proplist* proplist, bool is_sink, const QString& device_name,
                                    const QString& active_port_name) {
  const char* icon = proplist != nullptr ? pa_proplist_gets(proplist, PA_PROP_DEVICE_ICON_NAME) : nullptr;
  QString reported_icon = QString::fromUtf8(icon != nullptr ? icon : "");

  const char* form_factor = proplist != nullptr ? pa_proplist_gets(proplist, PA_PROP_DEVICE_FORM_FACTOR) : nullptr;
  const QString form_factor_str = QString::fromUtf8(form_factor != nullptr ? form_factor : "");
  const bool generic_card_icon = reported_icon.isEmpty() || reported_icon == QStringLiteral("audio-card") ||
                                 reported_icon.startsWith(QStringLiteral("audio-card-"));
  if (is_sink && generic_card_icon && looksLikeDigitalOutput(form_factor_str, device_name, active_port_name)) {
    return QStringLiteral("video-display");
  }
  if (!is_sink && generic_card_icon) {
    return QStringLiteral("audio-input-microphone");
  }
  if (!reported_icon.isEmpty()) {
    return reported_icon;
  }
  if (form_factor_str == QStringLiteral("headphone")) {
    return QStringLiteral("audio-headphones");
  }
  if (form_factor_str == QStringLiteral("headset") || form_factor_str == QStringLiteral("hands-free")) {
    return QStringLiteral("audio-headset");
  }
  if (form_factor_str == QStringLiteral("microphone")) {
    return QStringLiteral("audio-input-microphone");
  }
  if (form_factor_str == QStringLiteral("speaker") || form_factor_str == QStringLiteral("internal") ||
      form_factor_str.isEmpty()) {
    return is_sink ? QStringLiteral("audio-speakers") : QStringLiteral("audio-input-microphone");
  }
  return {};
}

static QString bluetoothCodecFromProplist(const pa_proplist* proplist) {
  if (proplist == nullptr) {
    return QStringLiteral("PCM");
  }
  const char* codec = pa_proplist_gets(proplist, "bluez.codec_name");
  if (codec != nullptr && *codec != '\0') {
    return QString::fromUtf8(codec);
  }
  codec = pa_proplist_gets(proplist, "bluetooth.codec");
  if (codec != nullptr && *codec != '\0') {
    return QString::fromUtf8(codec);
  }
  return QStringLiteral("PCM");
}

static QString propertyValue(const pa_proplist* proplist, const char* key) {
  const char* value = proplist != nullptr ? pa_proplist_gets(proplist, key) : nullptr;
  return QString::fromUtf8(value != nullptr ? value : "");
}

static void populateDeviceIdentity(AudioDevice& device, const pa_proplist* proplist, const char* port_name,
                                   const char* port_description) {
  device.raw_description = device.description;
  device.vendor_name = propertyValue(proplist, PA_PROP_DEVICE_VENDOR_NAME);
  device.product_name = propertyValue(proplist, PA_PROP_DEVICE_PRODUCT_NAME);
  device.form_factor = propertyValue(proplist, PA_PROP_DEVICE_FORM_FACTOR);
  device.port_name = QString::fromUtf8(port_name != nullptr ? port_name : "");
  device.port_description = QString::fromUtf8(port_description != nullptr ? port_description : "");

  device.bus = propertyValue(proplist, PA_PROP_DEVICE_BUS);
  device.location = propertyValue(proplist, PA_PROP_DEVICE_BUS_PATH);
  const QString device_description = propertyValue(proplist, PA_PROP_DEVICE_DESCRIPTION);
  device.display_name = device_description.isEmpty() ? device.description : device_description;
  if (device.display_name.isEmpty()) device.display_name = device.name;
}

template <class Info>
static void populatePort(AudioDevice& device, const Info* info) {
  device.card_id = info->card;
  const auto* port = info->active_port;
  if (port) {
    device.port_type = static_cast<int>(port->type);
    device.availability = port->available;
  }
  const auto& name = device.port_name;
  const bool input = device.type == AudioDeviceType::Source;
  const bool headset = device.form_factor == "headset" || device.form_factor == "hands-free";
  if (device.port_type == PA_DEVICE_PORT_TYPE_HDMI || name.contains("hdmi") || device.form_factor == "hdmi") {
    device.connector = "HDMI";
    device.monitor_name = propertyValue(info->proplist, "node.nick");
    if (device.monitor_name.isEmpty()) device.monitor_name = propertyValue(info->proplist, "alsa.name");
    device.display_name = device.monitor_name.isEmpty() ? device.port_description : device.monitor_name;
    device.icon_name = "video-display";
  } else if (device.port_type == PA_DEVICE_PORT_TYPE_SPDIF || name.contains("iec958") || name.contains("spdif")) {
    device.connector = "S/PDIF";
    device.icon_name = "audio-output-digital";
  } else if (device.bus == "usb" || device.bus == "bluetooth") {
    device.connector = device.bus_type;
    if (!device.product_name.isEmpty()) device.display_name = device.product_name;
    if (input && headset) device.display_name += " mic";
    if (!input && headset) device.icon_name = "audio-headset";
  } else if (input && !device.port_description.isEmpty()) {
    device.display_name = device.port_description;
    if (name == "analog-input-front-mic") device.display_name = "Front microphone";
  }
  if (device.display_name == "Built-in Audio") device.display_name = "Built-in audio";
  if (input) device.icon_name = "audio-input-microphone";
  device.stereo_test = pa_channel_map_has_position(&info->channel_map, PA_CHANNEL_POSITION_FRONT_LEFT) &&
                       pa_channel_map_has_position(&info->channel_map, PA_CHANNEL_POSITION_FRONT_RIGHT);
}

void PulseAudioBackend::setPulseAudioSystem(PulseAudioSystem* sys) { s_pa_system = sys; }

void PulseAudioBackend::resetPulseAudioSystem() { s_pa_system = nullptr; }

void PulseAudioBackend::setReconnectBackoffScheduleForTests(std::vector<int> delays_ms) {
  s_reconnect_backoff_ms = std::move(delays_ms);
}

void PulseAudioBackend::resetReconnectBackoffSchedule() { s_reconnect_backoff_ms = kDefaultReconnectBackoffMs; }

// ============================================================
namespace {
class MainloopLock {
 public:
  explicit MainloopLock(pa_threaded_mainloop* loop) : loop_(loop) { pulseSystem()->threaded_mainloop_lock(loop_); }
  ~MainloopLock() { pulseSystem()->threaded_mainloop_unlock(loop_); }
  MainloopLock(const MainloopLock&) = delete;
  MainloopLock& operator=(const MainloopLock&) = delete;
  MainloopLock(MainloopLock&&) = delete;
  MainloopLock& operator=(MainloopLock&&) = delete;

 private:
  pa_threaded_mainloop* loop_;
};

template <typename Handle, auto Release>
struct PulseDeleter {
  void operator()(Handle* handle) const { (pulseSystem()->*Release)(handle); }
};

template <typename Handle, auto Release>
using PulseHandle = std::unique_ptr<Handle, PulseDeleter<Handle, Release>>;
using Operation = PulseHandle<pa_operation, &PulseAudioSystem::pa_operation_unref>;
}  // namespace

struct PulseAudioBackend::Impl {
  struct VolumeRequest {
    Impl* owner;
    int percent;
    Operation operation;
  };

  std::list<VolumeRequest> requests;
  struct Move {
    Impl* owner;
    AudioStreamType type;
    uint32_t stream;
    uint32_t target;
    Operation operation;
  };
  std::list<Move> moves;
  QHash<uint32_t, QHash<QString, QString>> monitor_products;
  void move(AudioStreamType type, uint32_t stream, uint32_t target);
  static void cardCallback(pa_context*, const pa_card_info*, int, void*);
  static void moveCallback(pa_context*, int, void*);
  PulseAudioBackend* backend{nullptr};
  bool started{false};
  PulseHandle<pa_threaded_mainloop, &PulseAudioSystem::threaded_mainloop_free> mainloop;
  PulseHandle<pa_context, &PulseAudioSystem::pa_context_unref> context;
  std::atomic<uint64_t> generation{0};
  std::atomic<uint64_t> monitor_generation{0};

  template <typename Callback>
  void post(const Callback& callback) {
    QMetaObject::invokeMethod(
        backend,
        [this, current = generation.load(), callback] {
          if (generation == current) {
            callback(backend);
          }
        },
        Qt::QueuedConnection);
  }

  template <typename Callback>
  void postMonitor(const Callback& callback) {
    post([this, current = monitor_generation.load(), callback](PulseAudioBackend* self) {
      if (monitor_generation == current) {
        callback(self);
      }
    });
  }

  void finishRequest(VolumeRequest* request) {
    requests.remove_if([request](const auto& pending) { return &pending == request; });
  }

  QString default_sink_name;
  QString default_source_name;
  mutable QSet<quint64> metadata_warned_ids;
  PulseHandle<pa_stream, &PulseAudioSystem::pa_stream_unref> level_stream;
  bool level_stream_warned{false};
  bool level_monitor_requested{false};
  int level_stream_retry_count{0};

  [[nodiscard]] AudioDevice sinkToDevice(const pa_sink_info* info) const;
  [[nodiscard]] AudioDevice sourceToDevice(const pa_source_info* info) const;
  void warnIfMetadataMissing(const AudioDevice& dev) const;

  void startLevelStreamLocked();
  void scheduleMonitorRetry();
  void stopLevelStreamLocked();
  [[nodiscard]] static AudioStream sinkInputToStream(const pa_sink_input_info* info);
  [[nodiscard]] static AudioStream sourceOutputToStream(const pa_source_output_info* info);

  void onContextReady();
  void teardownContext();
  [[nodiscard]] bool connectNewContext();
  void queryServerInfo();
  void querySinks();
  void querySources();
  void querySinkInputs();
  void querySourceOutputs();

  void handleSinkEvent(pa_context* ctx, int evt, uint32_t idx);
  void handleSourceEvent(pa_context* ctx, int evt, uint32_t idx);
  void handleSinkInputEvent(pa_context* ctx, int evt, uint32_t idx);
  void handleSourceOutputEvent(pa_context* ctx, int evt, uint32_t idx);

  static void contextStateCallback(pa_context* ctx, void* userdata);
  static void subscribeCallback(pa_context* ctx, pa_subscription_event_type_t type, uint32_t idx, void* userdata);
  static void serverInfoCallback(pa_context* ctx, const pa_server_info* info, void* userdata);
  static void sinkListCallback(pa_context* ctx, const pa_sink_info* info, int eol, void* userdata);
  static void sourceListCallback(pa_context* ctx, const pa_source_info* info, int eol, void* userdata);
  static void sinkInputListCallback(pa_context* ctx, const pa_sink_input_info* info, int eol, void* userdata);
  static void sourceOutputListCallback(pa_context* ctx, const pa_source_output_info* info, int eol, void* userdata);
  static void sinkChangedCallback(pa_context* ctx, const pa_sink_info* info, int eol, void* userdata);
  static void sourceChangedCallback(pa_context* ctx, const pa_source_info* info, int eol, void* userdata);
  static void sinkInputChangedCallback(pa_context* ctx, const pa_sink_input_info* info, int eol, void* userdata);
  static void sourceOutputChangedCallback(pa_context* ctx, const pa_source_output_info* info, int eol, void* userdata);
  static void setSinkVolumeCallback(pa_context* ctx, const pa_sink_info* info, int eol, void* userdata);
  static void setSourceVolumeCallback(pa_context* ctx, const pa_source_info* info, int eol, void* userdata);
  static void setRecordingVolumeCallback(pa_context*, const pa_source_output_info*, int, void*);
  static void setSinkInputVolumeCallback(pa_context* ctx, const pa_sink_input_info* info, int eol, void* userdata);

  static void levelStreamStateCallback(pa_stream* stream, void* userdata);
  static void levelStreamReadCallback(pa_stream* stream, size_t length, void* userdata);
};

// ============================================================
// Conversion helpers
// ============================================================

AudioDevice PulseAudioBackend::Impl::sinkToDevice(const pa_sink_info* info) const {
  AudioDevice dev;
  dev.id = info->index;
  dev.name = QString::fromUtf8(info->name != nullptr ? info->name : "");
  dev.description = QString::fromUtf8(info->description != nullptr ? info->description : "");
  dev.volume = volumeToPercent(pa_cvolume_avg(&info->volume));
  dev.muted = info->mute != 0;
  dev.is_default = (dev.name == default_sink_name);
  dev.type = AudioDeviceType::Sink;
  dev.channel_count = static_cast<uint8_t>(info->channel_map.channels);
  dev.sample_rate = info->sample_spec.rate;
  const QString active_port_name =
      (info->active_port != nullptr)
          ? QString::fromUtf8(info->active_port->name != nullptr ? info->active_port->name : "")
          : QString();
  dev.bus_type = classifyBusType(info->proplist, dev.name, active_port_name);
  populateDeviceIdentity(dev, info->proplist, info->active_port != nullptr ? info->active_port->name : nullptr,
                         info->active_port != nullptr ? info->active_port->description : nullptr);
  dev.icon_name = iconNameFromProplist(info->proplist, /*is_sink=*/true, dev.name, active_port_name);
  populatePort(dev, info);
  if (dev.connector == "HDMI") {
    const auto product = monitor_products.value(dev.card_id).value(dev.port_name);
    if (!product.isEmpty()) dev.monitor_name = dev.display_name = product;
  }
  if (dev.bus_type == QStringLiteral("Bluetooth")) {
    dev.codec = bluetoothCodecFromProplist(info->proplist);
  }
  warnIfMetadataMissing(dev);
  return dev;
}

AudioDevice PulseAudioBackend::Impl::sourceToDevice(const pa_source_info* info) const {
  AudioDevice dev;
  dev.id = info->index;
  dev.name = QString::fromUtf8(info->name != nullptr ? info->name : "");
  dev.description = QString::fromUtf8(info->description != nullptr ? info->description : "");
  dev.volume = volumeToPercent(pa_cvolume_avg(&info->volume));
  dev.muted = info->mute != 0;
  dev.is_default = (dev.name == default_source_name);
  dev.type = AudioDeviceType::Source;
  dev.monitor_of_sink = info->monitor_of_sink;
  dev.channel_count = static_cast<uint8_t>(info->channel_map.channels);
  dev.sample_rate = info->sample_spec.rate;
  const QString active_port_name =
      (info->active_port != nullptr)
          ? QString::fromUtf8(info->active_port->name != nullptr ? info->active_port->name : "")
          : QString();
  dev.bus_type = classifyBusType(info->proplist, dev.name, active_port_name);
  populateDeviceIdentity(dev, info->proplist, info->active_port != nullptr ? info->active_port->name : nullptr,
                         info->active_port != nullptr ? info->active_port->description : nullptr);
  dev.icon_name = iconNameFromProplist(info->proplist, /*is_sink=*/false, dev.name, active_port_name);
  populatePort(dev, info);
  if (dev.bus_type == QStringLiteral("Bluetooth")) {
    dev.codec = bluetoothCodecFromProplist(info->proplist);
  }
  warnIfMetadataMissing(dev);
  return dev;
}

void PulseAudioBackend::Impl::warnIfMetadataMissing(const AudioDevice& dev) const {
  // PipeWire creates this fallback sink without a hardware bus.
  const bool is_fallback_sink = dev.type == AudioDeviceType::Sink && dev.name == QStringLiteral("auto_null");
  const bool metadata_missing =
      (dev.bus_type == QStringLiteral("Unknown") && !is_fallback_sink) || dev.icon_name.isEmpty();
  const quint64 warning_key = (static_cast<quint64>(dev.type) << 32U) | dev.id;
  if (!metadata_missing || metadata_warned_ids.contains(warning_key)) {
    return;
  }
  metadata_warned_ids.insert(warning_key);
  qCWarning(lcAudioBackend) << "PulseAudioBackend: incomplete metadata for device id" << dev.id << "name" << dev.name;
}

// Assumes the threaded mainloop lock is already held by the caller.
void PulseAudioBackend::Impl::startLevelStreamLocked() {
  if (!level_monitor_requested || !context || level_stream || default_source_name.isEmpty()) {
    return;
  }

  pa_sample_spec sample_spec{};
  sample_spec.format = PA_SAMPLE_FLOAT32LE;
  sample_spec.rate = 30;
  sample_spec.channels = 1;

  ++monitor_generation;
  level_stream.reset(pulseSystem()->pa_stream_new(context.get(), "holonight-shell-input-level", &sample_spec, nullptr));
  auto* stream = level_stream.get();
  if (stream == nullptr) {
    scheduleMonitorRetry();
    return;
  }

  pulseSystem()->pa_stream_set_state_callback(stream, levelStreamStateCallback, this);
  pulseSystem()->pa_stream_set_read_callback(stream, levelStreamReadCallback, this);

  pa_buffer_attr attr{};
  attr.maxlength = UINT32_MAX;
  attr.fragsize = pa_frame_size(&sample_spec);

  // PulseAudio defines this C enum as a combinable bitmask.
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  const auto flags = static_cast<pa_stream_flags_t>(PA_STREAM_DONT_MOVE | PA_STREAM_PEAK_DETECT |
                                                    PA_STREAM_ADJUST_LATENCY | PA_STREAM_AUTO_TIMING_UPDATE);
  const int connect_result =
      pulseSystem()->pa_stream_connect_record(stream, default_source_name.toUtf8().constData(), &attr, flags);
  if (connect_result < 0) {
    pulseSystem()->pa_stream_set_state_callback(stream, nullptr, nullptr);
    pulseSystem()->pa_stream_set_read_callback(stream, nullptr, nullptr);
    level_stream.reset();
    qCWarning(lcAudioBackend) << "PulseAudioBackend: failed to connect input level monitor stream";
    scheduleMonitorRetry();
    return;
  }
  level_stream_warned = false;
}

// Assumes the threaded mainloop lock is already held by the caller.
void PulseAudioBackend::Impl::stopLevelStreamLocked() {
  ++monitor_generation;
  if (level_stream == nullptr) {
    return;
  }
  pulseSystem()->pa_stream_set_state_callback(level_stream.get(), nullptr, nullptr);
  pulseSystem()->pa_stream_set_read_callback(level_stream.get(), nullptr, nullptr);
  pulseSystem()->pa_stream_disconnect(level_stream.get());
  level_stream.reset();
}

void PulseAudioBackend::Impl::levelStreamStateCallback(pa_stream* stream, void* userdata) {
  auto* impl = static_cast<Impl*>(userdata);
  const pa_stream_state_t state = pulseSystem()->pa_stream_get_state(stream);
  if (state == PA_STREAM_READY) {
    return;
  }
  if (state != PA_STREAM_FAILED) {
    return;
  }
  impl->postMonitor([](auto* self) { emit self->inputLevelChanged(0); });
  if (!impl->level_stream_warned) {
    impl->level_stream_warned = true;
    qCWarning(lcAudioBackend) << "PulseAudioBackend: input level monitor stream failed";
  }
  impl->scheduleMonitorRetry();
}

void PulseAudioBackend::Impl::levelStreamReadCallback(pa_stream* stream, size_t /*length*/, void* userdata) {
  auto* impl = static_cast<Impl*>(userdata);
  const void* data = nullptr;
  size_t bytes = 0;
  if (pulseSystem()->pa_stream_peek(stream, &data, &bytes) != 0) {
    return;
  }
  if (data == nullptr && bytes == 0) {
    return;
  }
  if (data == nullptr && bytes > 0) {
    pulseSystem()->pa_stream_drop(stream);
    return;
  }

  float sample = 0.0F;
  if (bytes >= sizeof(float)) {
    std::memcpy(&sample, data, sizeof(float));
  }
  const int level = std::clamp(static_cast<int>(std::abs(sample) * 100.0F), 0, 100);
  pulseSystem()->pa_stream_drop(stream);

  impl->postMonitor([level](auto* self) { emit self->inputLevelChanged(level); });
}

AudioStream PulseAudioBackend::Impl::sinkInputToStream(const pa_sink_input_info* info) {
  AudioStream stream;
  stream.id = info->index;
  stream.name = QString::fromUtf8(info->name != nullptr ? info->name : "");
  const char* app_id = pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_ID);
  stream.application_id = QString::fromUtf8(app_id != nullptr ? app_id : "");
  const char* binary = pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_PROCESS_BINARY);
  stream.process_binary = QString::fromUtf8(binary != nullptr ? binary : "");
  const char* app_name = pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_NAME);
  stream.application = QString::fromUtf8(app_name != nullptr ? app_name : "");
  const char* icon = pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_ICON_NAME);
  stream.icon_name = QString::fromUtf8(icon != nullptr ? icon : "");
  stream.device = info->sink;
  stream.volume = volumeToPercent(pa_cvolume_avg(&info->volume));
  stream.muted = info->mute != 0;
  stream.type = AudioStreamType::SinkInput;
  stream.corked = info->corked;
  stream.has_volume = info->has_volume;
  stream.volume_writable = info->volume_writable;
  stream.internal = stream.name == "holonight-shell-input-level" || stream.name == "holonight-audio-test" ||
                    propertyValue(info->proplist, "holonight.audio.internal") == "1";
  stream.movable = !stream.internal;
  return stream;
}

AudioStream PulseAudioBackend::Impl::sourceOutputToStream(const pa_source_output_info* info) {
  AudioStream stream;
  stream.id = info->index;
  stream.name = QString::fromUtf8(info->name != nullptr ? info->name : "");
  const char* app_id = pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_ID);
  stream.application_id = QString::fromUtf8(app_id != nullptr ? app_id : "");
  const char* binary = pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_PROCESS_BINARY);
  stream.process_binary = QString::fromUtf8(binary != nullptr ? binary : "");
  const char* app_name = pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_NAME);
  stream.application = QString::fromUtf8(app_name != nullptr ? app_name : "");
  const char* icon = pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_ICON_NAME);
  stream.icon_name = QString::fromUtf8(icon != nullptr ? icon : "");
  stream.device = info->source;
  stream.volume = volumeToPercent(pa_cvolume_avg(&info->volume));
  stream.muted = info->mute != 0;
  stream.type = AudioStreamType::SourceOutput;
  stream.corked = info->corked;
  stream.has_volume = info->has_volume;
  stream.volume_writable = info->volume_writable;
  stream.internal = stream.name == "holonight-shell-input-level" || stream.name == "holonight-audio-test" ||
                    propertyValue(info->proplist, "holonight.audio.internal") == "1";
  stream.movable = !stream.internal;
  return stream;
}

// ============================================================
// Context lifecycle
// ============================================================

void PulseAudioBackend::Impl::onContextReady() {
  const int subscription_mask = PA_SUBSCRIPTION_MASK_SINK | PA_SUBSCRIPTION_MASK_SOURCE |
                                PA_SUBSCRIPTION_MASK_SINK_INPUT | PA_SUBSCRIPTION_MASK_SOURCE_OUTPUT |
                                PA_SUBSCRIPTION_MASK_SERVER | PA_SUBSCRIPTION_MASK_CARD;
  // PulseAudio defines this C enum as a combinable bitmask.
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  const auto subscription_flags = static_cast<pa_subscription_mask_t>(subscription_mask);
  const Operation operation(pulseSystem()->pa_context_subscribe(context.get(), subscription_flags, nullptr, nullptr));

  const Operation cards(pulseSystem()->pa_context_get_card_info_list(context.get(), cardCallback, this));
  queryServerInfo();

  post([](auto* self) {
    const auto current = self->impl_->generation.load();
    emit self->availableChanged(true);
    if (self->impl_->generation == current) {
      self->onReconnectSucceeded();
    }
  });
}

void PulseAudioBackend::Impl::teardownContext() {
  if (!context) {
    return;
  }
  MainloopLock lock(mainloop.get());
  ++generation;
  stopLevelStreamLocked();
  level_stream_retry_count = 0;
  default_sink_name.clear();
  default_source_name.clear();
  metadata_warned_ids.clear();
  for (const auto& request : requests) {
    pulseSystem()->pa_operation_cancel(request.operation.get());
  }
  requests.clear();
  for (const auto& request : moves) pulseSystem()->pa_operation_cancel(request.operation.get());
  moves.clear();
  monitor_products.clear();
  pulseSystem()->pa_context_set_state_callback(context.get(), nullptr, nullptr);
  pulseSystem()->pa_context_set_subscribe_callback(context.get(), nullptr, nullptr);
  pulseSystem()->pa_context_disconnect(context.get());
  context.reset();
}

bool PulseAudioBackend::Impl::connectNewContext() {
  MainloopLock lock(mainloop.get());
  ++generation;
  context.reset(
      pulseSystem()->pa_context_new(pulseSystem()->threaded_mainloop_get_api(mainloop.get()), "holonight-shell"));
  if (!context) {
    qCWarning(lcAudioBackend) << "PulseAudioBackend: failed to create context";
    return false;
  }

  pulseSystem()->pa_context_set_state_callback(context.get(), contextStateCallback, this);
  pulseSystem()->pa_context_set_subscribe_callback(context.get(), subscribeCallback, this);
  const bool connected = pulseSystem()->pa_context_connect(context.get(), nullptr, PA_CONTEXT_NOFLAGS, nullptr) >= 0;
  if (!connected) {
    qCWarning(lcAudioBackend) << "PulseAudioBackend: pa_context_connect failed:"
                              << pa_strerror(pulseSystem()->pa_context_errno(context.get()));
  }
  return connected;
}

void PulseAudioBackend::Impl::queryServerInfo() {
  const Operation operation(pulseSystem()->pa_context_get_server_info(context.get(), serverInfoCallback, this));
}

void PulseAudioBackend::Impl::querySinks() {
  const Operation operation(pulseSystem()->pa_context_get_sink_info_list(context.get(), sinkListCallback, this));
}

void PulseAudioBackend::Impl::querySources() {
  const Operation operation(pulseSystem()->pa_context_get_source_info_list(context.get(), sourceListCallback, this));
}

void PulseAudioBackend::Impl::querySinkInputs() {
  const Operation operation(
      pulseSystem()->pa_context_get_sink_input_info_list(context.get(), sinkInputListCallback, this));
}

void PulseAudioBackend::Impl::querySourceOutputs() {
  const Operation operation(
      pulseSystem()->pa_context_get_source_output_info_list(context.get(), sourceOutputListCallback, this));
}

// ============================================================
// Subscribe event dispatch
// ============================================================

void PulseAudioBackend::Impl::handleSinkEvent(pa_context* ctx, int evt, uint32_t idx) {
  if (evt == PA_SUBSCRIPTION_EVENT_REMOVE) {
    metadata_warned_ids.remove((static_cast<quint64>(AudioDeviceType::Sink) << 32U) | idx);
    post([idx](auto* self) { emit self->sinkRemoved(idx); });
    return;
  }
  using SinkInfoCb = pa_sink_info_cb_t;
  SinkInfoCb callback = (evt == PA_SUBSCRIPTION_EVENT_NEW) ? sinkListCallback : sinkChangedCallback;
  const Operation operation(pulseSystem()->pa_context_get_sink_info_by_index(ctx, idx, callback, this));
}

void PulseAudioBackend::Impl::handleSourceEvent(pa_context* ctx, int evt, uint32_t idx) {
  if (evt == PA_SUBSCRIPTION_EVENT_REMOVE) {
    metadata_warned_ids.remove((static_cast<quint64>(AudioDeviceType::Source) << 32U) | idx);
    post([idx](auto* self) { emit self->sourceRemoved(idx); });
    return;
  }
  using SourceInfoCb = pa_source_info_cb_t;
  SourceInfoCb callback = (evt == PA_SUBSCRIPTION_EVENT_NEW) ? sourceListCallback : sourceChangedCallback;
  const Operation operation(pulseSystem()->pa_context_get_source_info_by_index(ctx, idx, callback, this));
}

void PulseAudioBackend::Impl::handleSinkInputEvent(pa_context* ctx, int evt, uint32_t idx) {
  if (evt == PA_SUBSCRIPTION_EVENT_REMOVE) {
    post([idx](auto* self) { emit self->streamRemovedByType(AudioStreamType::SinkInput, idx); });
    return;
  }
  using SinkInputInfoCb = pa_sink_input_info_cb_t;
  SinkInputInfoCb callback = (evt == PA_SUBSCRIPTION_EVENT_NEW) ? sinkInputListCallback : sinkInputChangedCallback;
  const Operation operation(pulseSystem()->pa_context_get_sink_input_info(ctx, idx, callback, this));
}

void PulseAudioBackend::Impl::handleSourceOutputEvent(pa_context* ctx, int evt, uint32_t idx) {
  if (evt == PA_SUBSCRIPTION_EVENT_REMOVE) {
    post([idx](auto* self) { emit self->streamRemovedByType(AudioStreamType::SourceOutput, idx); });
    return;
  }
  using SourceOutputInfoCb = pa_source_output_info_cb_t;
  SourceOutputInfoCb callback =
      (evt == PA_SUBSCRIPTION_EVENT_NEW) ? sourceOutputListCallback : sourceOutputChangedCallback;
  const Operation operation(pulseSystem()->pa_context_get_source_output_info(ctx, idx, callback, this));
}

// ============================================================
// PA static callbacks
// ============================================================

void PulseAudioBackend::Impl::contextStateCallback(pa_context* ctx, void* userdata) {
  auto* impl = static_cast<Impl*>(userdata);
  switch (pulseSystem()->pa_context_get_state(ctx)) {
    case PA_CONTEXT_READY:
      impl->onContextReady();
      break;
    case PA_CONTEXT_FAILED:
    case PA_CONTEXT_TERMINATED: {
      impl->post([](auto* self) { self->onContextLost(); });
      break;
    }
    default:
      break;
  }
}

void PulseAudioBackend::Impl::subscribeCallback(pa_context* ctx, pa_subscription_event_type_t type, uint32_t idx,
                                                void* userdata) {
  auto* impl = static_cast<Impl*>(userdata);
  const int facility = static_cast<int>(type) & static_cast<int>(PA_SUBSCRIPTION_EVENT_FACILITY_MASK);
  const int evt = static_cast<int>(type) & static_cast<int>(PA_SUBSCRIPTION_EVENT_TYPE_MASK);

  if (facility == PA_SUBSCRIPTION_EVENT_SINK) {
    impl->handleSinkEvent(ctx, evt, idx);
  } else if (facility == PA_SUBSCRIPTION_EVENT_SOURCE) {
    impl->handleSourceEvent(ctx, evt, idx);
  } else if (facility == PA_SUBSCRIPTION_EVENT_SINK_INPUT) {
    impl->handleSinkInputEvent(ctx, evt, idx);
  } else if (facility == PA_SUBSCRIPTION_EVENT_SOURCE_OUTPUT) {
    impl->handleSourceOutputEvent(ctx, evt, idx);
  } else if (facility == PA_SUBSCRIPTION_EVENT_CARD) {
    if (evt == PA_SUBSCRIPTION_EVENT_REMOVE) {
      impl->monitor_products.remove(idx);
      impl->post([idx](auto* self) { emit self->cardRemoved(idx); });
    } else {
      const Operation card(pulseSystem()->pa_context_get_card_info_by_index(ctx, idx, cardCallback, impl));
      impl->querySinks();
      impl->querySources();
    }
  } else if (facility == PA_SUBSCRIPTION_EVENT_SERVER) {
    impl->queryServerInfo();
  }
}

void PulseAudioBackend::Impl::serverInfoCallback(pa_context* /*ctx*/, const pa_server_info* info, void* userdata) {
  if (info == nullptr) {
    return;
  }
  auto* impl = static_cast<Impl*>(userdata);
  const QString new_default_source_name =
      QString::fromUtf8(info->default_source_name != nullptr ? info->default_source_name : "");
  const bool source_changed = new_default_source_name != impl->default_source_name;
  impl->default_sink_name = QString::fromUtf8(info->default_sink_name != nullptr ? info->default_sink_name : "");
  impl->default_source_name = new_default_source_name;
  impl->querySinks();
  impl->querySources();
  impl->querySinkInputs();
  impl->querySourceOutputs();
  if (source_changed) {
    impl->stopLevelStreamLocked();
    impl->level_stream_retry_count = 0;
    impl->startLevelStreamLocked();
  }
}

void PulseAudioBackend::Impl::sinkListCallback(pa_context* /*ctx*/, const pa_sink_info* info, int eol, void* userdata) {
  if (eol != 0 || info == nullptr) {
    return;
  }
  auto* impl = static_cast<Impl*>(userdata);
  AudioDevice dev = impl->sinkToDevice(info);
  impl->post([dev](auto* self) { emit self->deviceAdded(dev); });
}

void PulseAudioBackend::Impl::sourceListCallback(pa_context* /*ctx*/, const pa_source_info* info, int eol,
                                                 void* userdata) {
  if (eol != 0 || info == nullptr) {
    return;
  }
  if (info->monitor_of_sink != PA_INVALID_INDEX) {
    return;  // skip monitor sources (loopback of a sink) — not real input
             // devices
  }
  auto* impl = static_cast<Impl*>(userdata);
  AudioDevice dev = impl->sourceToDevice(info);
  impl->post([dev](auto* self) { emit self->deviceAdded(dev); });
}

void PulseAudioBackend::Impl::sinkInputListCallback(pa_context* /*ctx*/, const pa_sink_input_info* info, int eol,
                                                    void* userdata) {
  if (eol != 0 || info == nullptr) {
    return;
  }
  auto* impl = static_cast<Impl*>(userdata);
  AudioStream stream = sinkInputToStream(info);
  impl->post([stream](auto* self) { emit self->streamAdded(stream); });
}

void PulseAudioBackend::Impl::sourceOutputListCallback(pa_context* /*ctx*/, const pa_source_output_info* info, int eol,
                                                       void* userdata) {
  if (eol != 0 || info == nullptr) {
    return;
  }
  auto* impl = static_cast<Impl*>(userdata);
  AudioStream stream = sourceOutputToStream(info);
  impl->post([stream](auto* self) { emit self->streamAdded(stream); });
}

void PulseAudioBackend::Impl::sinkChangedCallback(pa_context* /*ctx*/, const pa_sink_info* info, int eol,
                                                  void* userdata) {
  if (eol != 0 || info == nullptr) {
    return;
  }
  auto* impl = static_cast<Impl*>(userdata);
  AudioDevice dev = impl->sinkToDevice(info);
  impl->post([dev](auto* self) { emit self->deviceChanged(dev); });
}

void PulseAudioBackend::Impl::sourceChangedCallback(pa_context* /*ctx*/, const pa_source_info* info, int eol,
                                                    void* userdata) {
  if (eol != 0 || info == nullptr) {
    return;
  }
  if (info->monitor_of_sink != PA_INVALID_INDEX) {
    return;  // skip monitor sources (loopback of a sink) — not real input
             // devices
  }
  auto* impl = static_cast<Impl*>(userdata);
  AudioDevice dev = impl->sourceToDevice(info);
  impl->post([dev](auto* self) { emit self->deviceChanged(dev); });
}

void PulseAudioBackend::Impl::sinkInputChangedCallback(pa_context* /*ctx*/, const pa_sink_input_info* info, int eol,
                                                       void* userdata) {
  if (eol != 0 || info == nullptr) {
    return;
  }
  auto* impl = static_cast<Impl*>(userdata);
  AudioStream stream = sinkInputToStream(info);
  // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks)
  impl->post([stream](auto* self) { emit self->streamChanged(stream); });
}

void PulseAudioBackend::Impl::sourceOutputChangedCallback(pa_context* /*ctx*/, const pa_source_output_info* info,
                                                          int eol, void* userdata) {
  if (eol != 0 || info == nullptr) {
    return;
  }
  auto* impl = static_cast<Impl*>(userdata);
  AudioStream stream = sourceOutputToStream(info);
  // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks)
  impl->post([stream](auto* self) { emit self->streamChanged(stream); });
}

void PulseAudioBackend::Impl::setSinkVolumeCallback(pa_context* ctx, const pa_sink_info* info, int eol,
                                                    void* userdata) {
  auto* request = static_cast<VolumeRequest*>(userdata);
  if (eol != 0 || info == nullptr) {
    request->owner->finishRequest(request);
    return;
  }
  pa_cvolume volume;
  pa_cvolume_set(&volume, std::max(1U, static_cast<unsigned>(info->volume.channels)),
                 volumeFromPercent(request->percent));
  const Operation operation(
      pulseSystem()->pa_context_set_sink_volume_by_index(ctx, info->index, &volume, nullptr, nullptr));
}

void PulseAudioBackend::Impl::setSourceVolumeCallback(pa_context* ctx, const pa_source_info* info, int eol,
                                                      void* userdata) {
  auto* request = static_cast<VolumeRequest*>(userdata);
  if (eol != 0 || info == nullptr) {
    request->owner->finishRequest(request);
    return;
  }
  pa_cvolume volume;
  pa_cvolume_set(&volume, std::max(1U, static_cast<unsigned>(info->volume.channels)),
                 volumeFromPercent(request->percent));
  const Operation operation(
      pulseSystem()->pa_context_set_source_volume_by_index(ctx, info->index, &volume, nullptr, nullptr));
}

void PulseAudioBackend::Impl::setSinkInputVolumeCallback(pa_context* ctx, const pa_sink_input_info* info, int eol,
                                                         void* userdata) {
  auto* request = static_cast<VolumeRequest*>(userdata);
  if (eol != 0 || info == nullptr) {
    request->owner->finishRequest(request);
    return;
  }
  pa_cvolume volume;
  pa_cvolume_set(&volume, std::max(1U, static_cast<unsigned>(info->volume.channels)),
                 volumeFromPercent(request->percent));
  const Operation operation(
      pulseSystem()->pa_context_set_sink_input_volume(ctx, info->index, &volume, nullptr, nullptr));
}

// ============================================================
// PulseAudioBackend public methods
// ============================================================

PulseAudioBackend::PulseAudioBackend(QObject* parent)
    : AudioBackend(parent), reconnect_timer_(new QTimer(this)), impl_(std::make_unique<Impl>()) {
  impl_->backend = this;
  reconnect_timer_->setSingleShot(true);
  connect(reconnect_timer_, &QTimer::timeout, this, &PulseAudioBackend::attemptReconnect);
}

PulseAudioBackend::~PulseAudioBackend() { PulseAudioBackend::stop(); }

void PulseAudioBackend::start() {
  if (impl_->started) {
    return;
  }
  impl_->started = true;
  reconnect_attempt_ = 0;
  attemptReconnect();
}

void PulseAudioBackend::onContextLost() {
  if (!impl_->started || reconnect_timer_->isActive()) {
    return;
  }
  impl_->teardownContext();
  const auto generation = impl_->generation.load();
  emit availableChanged(false);
  if (!impl_->started || generation != impl_->generation) {
    return;
  }
  setHealthState(AudioHealthState::Reconnecting);
  if (impl_->started && generation == impl_->generation) {
    scheduleReconnect();
  }
}

void PulseAudioBackend::onReconnectSucceeded() {
  reconnect_attempt_ = 0;
  reconnect_timer_->stop();
  setHealthState(AudioHealthState::Connected);
}

void PulseAudioBackend::attemptReconnect() {
  if (!impl_->mainloop) {
    impl_->mainloop.reset(pulseSystem()->threaded_mainloop_new());
    if (!impl_->mainloop || pulseSystem()->threaded_mainloop_get_api(impl_->mainloop.get()) == nullptr ||
        pulseSystem()->threaded_mainloop_start(impl_->mainloop.get()) < 0) {
      impl_->mainloop.reset();
      onContextLost();
      return;
    }
  }
  if (!impl_->connectNewContext()) {
    onContextLost();
  }
}

void PulseAudioBackend::scheduleReconnect() {
  if (reconnect_attempt_ >= kMaxReconnectAttempts) {
    setHealthState(AudioHealthState::Failed);
    return;
  }
  const auto schedule_index = std::min(static_cast<size_t>(reconnect_attempt_), s_reconnect_backoff_ms.size() - 1);
  const int delay_ms = s_reconnect_backoff_ms[schedule_index];
  ++reconnect_attempt_;
  reconnect_timer_->start(delay_ms);
}

void PulseAudioBackend::setHealthState(AudioHealthState state) {
  if (health_state_ == state) {
    return;
  }
  health_state_ = state;
  emit healthStateChanged(health_state_);
}

void PulseAudioBackend::startInputLevelMonitor() {
  if (!impl_->mainloop) {
    impl_->level_monitor_requested = true;
    return;
  }
  MainloopLock lock(impl_->mainloop.get());
  if (!impl_->level_monitor_requested) {
    impl_->level_monitor_requested = true;
    impl_->startLevelStreamLocked();
  }
}

void PulseAudioBackend::stopInputLevelMonitor() {
  if (!impl_->mainloop) {
    impl_->level_monitor_requested = false;
    return;
  }
  MainloopLock lock(impl_->mainloop.get());
  impl_->level_monitor_requested = false;
  impl_->level_stream_retry_count = 0;
  impl_->stopLevelStreamLocked();
  impl_->postMonitor([](auto* self) { emit self->inputLevelChanged(0); });
}

void PulseAudioBackend::Impl::scheduleMonitorRetry() {
  post([this, current = monitor_generation.load()](auto*) {
    MainloopLock lock(mainloop.get());
    if (monitor_generation != current) {
      return;
    }
    constexpr int kMaximumLevelStreamRetries = 3;
    if (!level_monitor_requested || level_stream_retry_count >= kMaximumLevelStreamRetries) {
      return;
    }
    ++level_stream_retry_count;
    stopLevelStreamLocked();
    startLevelStreamLocked();
  });
}

void PulseAudioBackend::stop() {
  reconnect_timer_->stop();
  impl_->teardownContext();
  impl_->level_monitor_requested = false;
  if (impl_->mainloop) {
    pulseSystem()->threaded_mainloop_stop(impl_->mainloop.get());
  }
  impl_->mainloop.reset();
  impl_->started = false;
}

void PulseAudioBackend::setDeviceVolume(uint32_t idx, int percent) {
  if (impl_->context == nullptr || impl_->mainloop == nullptr) {
    return;
  }
  MainloopLock lock(impl_->mainloop.get());
  auto& request = impl_->requests.emplace_back(impl_.get(), percent, Operation{});
  request.operation.reset(pulseSystem()->pa_context_get_sink_info_by_index(impl_->context.get(), idx,
                                                                           Impl::setSinkVolumeCallback, &request));
  if (!request.operation) {
    impl_->requests.pop_back();
  }
}

void PulseAudioBackend::setDeviceMuted(uint32_t idx, bool muted) {
  if (impl_->context == nullptr || impl_->mainloop == nullptr) {
    return;
  }
  MainloopLock lock(impl_->mainloop.get());
  const Operation operation(
      pulseSystem()->pa_context_set_sink_mute_by_index(impl_->context.get(), idx, muted ? 1 : 0, nullptr, nullptr));
}

void PulseAudioBackend::setSourceVolume(uint32_t idx, int percent) {
  if (impl_->context == nullptr || impl_->mainloop == nullptr) {
    return;
  }
  MainloopLock lock(impl_->mainloop.get());
  auto& request = impl_->requests.emplace_back(impl_.get(), percent, Operation{});
  request.operation.reset(pulseSystem()->pa_context_get_source_info_by_index(impl_->context.get(), idx,
                                                                             Impl::setSourceVolumeCallback, &request));
  if (!request.operation) {
    impl_->requests.pop_back();
  }
}

void PulseAudioBackend::setSourceMuted(uint32_t idx, bool muted) {
  if (impl_->context == nullptr || impl_->mainloop == nullptr) {
    return;
  }
  MainloopLock lock(impl_->mainloop.get());
  const Operation operation(
      pulseSystem()->pa_context_set_source_mute_by_index(impl_->context.get(), idx, muted ? 1 : 0, nullptr, nullptr));
}

void PulseAudioBackend::setDefaultOutput(uint32_t idx) {
  if (impl_->context == nullptr || impl_->mainloop == nullptr) {
    return;
  }
  const QString name = QString::number(idx);
  MainloopLock lock(impl_->mainloop.get());
  const Operation operation(
      pulseSystem()->pa_context_set_default_sink(impl_->context.get(), name.toUtf8().constData(), nullptr, nullptr));
}

void PulseAudioBackend::setDefaultInput(uint32_t idx) {
  if (impl_->context == nullptr || impl_->mainloop == nullptr) {
    return;
  }
  const QString name = QString::number(idx);
  MainloopLock lock(impl_->mainloop.get());
  const Operation operation(
      pulseSystem()->pa_context_set_default_source(impl_->context.get(), name.toUtf8().constData(), nullptr, nullptr));
}

void PulseAudioBackend::setDefaultOutputByName(const QString& name) {
  if (impl_->context == nullptr || impl_->mainloop == nullptr) {
    return;
  }
  MainloopLock lock(impl_->mainloop.get());
  const Operation operation(
      pulseSystem()->pa_context_set_default_sink(impl_->context.get(), name.toUtf8().constData(), nullptr, nullptr));
}

void PulseAudioBackend::setDefaultInputByName(const QString& name) {
  if (impl_->context == nullptr || impl_->mainloop == nullptr) {
    return;
  }
  MainloopLock lock(impl_->mainloop.get());
  const Operation operation(
      pulseSystem()->pa_context_set_default_source(impl_->context.get(), name.toUtf8().constData(), nullptr, nullptr));
}

void PulseAudioBackend::setStreamVolume(uint32_t idx, int percent) {
  if (impl_->context == nullptr || impl_->mainloop == nullptr) {
    return;
  }
  MainloopLock lock(impl_->mainloop.get());
  auto& request = impl_->requests.emplace_back(impl_.get(), percent, Operation{});
  request.operation.reset(pulseSystem()->pa_context_get_sink_input_info(impl_->context.get(), idx,
                                                                        Impl::setSinkInputVolumeCallback, &request));
  if (!request.operation) {
    impl_->requests.pop_back();
  }
}

void PulseAudioBackend::setStreamMuted(uint32_t idx, bool muted) {
  if (impl_->context == nullptr || impl_->mainloop == nullptr) {
    return;
  }
  MainloopLock lock(impl_->mainloop.get());
  const Operation operation(
      pulseSystem()->pa_context_set_sink_input_mute(impl_->context.get(), idx, muted ? 1 : 0, nullptr, nullptr));
}

void PulseAudioBackend::Impl::cardCallback(pa_context*, const pa_card_info* info, int eol, void* data) {
  if (eol || !info) return;
  auto* impl = static_cast<Impl*>(data);
  const auto* props = info->proplist;
  QVariantMap card{{"id", info->index},
                   {"name", QString::fromUtf8(info->name)},
                   {"model", propertyValue(props, PA_PROP_DEVICE_DESCRIPTION)},
                   {"vendor", propertyValue(props, PA_PROP_DEVICE_VENDOR_NAME)},
                   {"bus", propertyValue(props, PA_PROP_DEVICE_BUS)},
                   {"vendorId", propertyValue(props, PA_PROP_DEVICE_VENDOR_ID)},
                   {"productId", propertyValue(props, PA_PROP_DEVICE_PRODUCT_ID)},
                   {"alsa", propertyValue(props, "api.alsa.card")},
                   {"serial", propertyValue(props, "object.serial")},
                   {"location", propertyValue(props, PA_PROP_DEVICE_BUS_PATH)}};
  if (card["model"] == "Built-in Audio") card["model"] = "Built-in audio";
  if (info->active_profile2) card["active"] = QString::fromUtf8(info->active_profile2->name);
  QVariantList profiles, ports;
  for (uint32_t i = 0; i < info->n_profiles && info->profiles2; ++i) {
    const auto* p = info->profiles2[i];
    profiles.append(QVariantMap{{"name", QString::fromUtf8(p->name)},
                                {"description", QString::fromUtf8(p->description)},
                                {"available", p->available != 0},
                                {"outputs", p->n_sinks},
                                {"inputs", p->n_sources}});
  }
  for (uint32_t i = 0; i < info->n_ports; ++i) {
    const auto* p = info->ports[i];
    ports.append(QVariantMap{{"name", QString::fromUtf8(p->name)},
                             {"description", QString::fromUtf8(p->description)},
                             {"availability", p->available},
                             {"type", p->type},
                             {"product", propertyValue(p->proplist, PA_PROP_DEVICE_PRODUCT_NAME)}});
  }
  auto& products = impl->monitor_products[info->index];
  products.clear();
  for (const auto& port : ports)
    products.insert(port.toMap().value("name").toString(), port.toMap().value("product").toString());
  card["profiles"] = profiles;
  card["ports"] = ports;
  impl->post([card](auto* self) { emit self->cardChanged(card); });
}

void PulseAudioBackend::Impl::moveCallback(pa_context*, int success, void* data) {
  auto* request = static_cast<Move*>(data);
  auto* impl = request->owner;
  if (!success) {
    impl->post([type = request->type, stream = request->stream, target = request->target](auto* self) {
      emit self->moveFailed(type, stream, target);
    });
  }
  impl->moves.remove_if([request](const auto& pending) { return &pending == request; });
}

void PulseAudioBackend::Impl::move(AudioStreamType type, uint32_t stream, uint32_t target) {
  if (!context || !mainloop) {
    emit backend->moveFailed(type, stream, target);
    return;
  }
  MainloopLock lock(mainloop.get());
  auto& request = moves.emplace_back(this, type, stream, target, Operation{});
  auto* system = pulseSystem();
  request.operation.reset(
      type == AudioStreamType::SourceOutput
          ? system->pa_context_move_source_output_by_index(context.get(), stream, target, moveCallback, &request)
          : system->pa_context_move_sink_input_by_index(context.get(), stream, target, moveCallback, &request));
  if (!request.operation) moveCallback(nullptr, 0, &request);
}

void PulseAudioBackend::moveStreamToDevice(uint32_t stream, uint32_t target) {
  impl_->move(AudioStreamType::SinkInput, stream, target);
}

void PulseAudioBackend::moveStreamToSource(uint32_t stream, uint32_t target) {
  impl_->move(AudioStreamType::SourceOutput, stream, target);
}

void PulseAudioBackend::Impl::setRecordingVolumeCallback(pa_context* ctx, const pa_source_output_info* info, int eol,
                                                         void* data) {
  auto* request = static_cast<VolumeRequest*>(data);
  if (eol || !info) {
    request->owner->finishRequest(request);
    return;
  }
  if (!info->has_volume || !info->volume_writable) return;
  pa_cvolume volume;
  pa_cvolume_set(&volume, info->volume.channels, volumeFromPercent(request->percent));
  const Operation operation(
      pulseSystem()->pa_context_set_source_output_volume(ctx, info->index, &volume, nullptr, nullptr));
}

void PulseAudioBackend::setRecordingVolume(uint32_t stream, int percent) {
  if (!impl_->context || !impl_->mainloop) return;
  MainloopLock lock(impl_->mainloop.get());
  auto& request = impl_->requests.emplace_back(impl_.get(), percent, Operation{});
  request.operation.reset(pulseSystem()->pa_context_get_source_output_info(impl_->context.get(), stream,
                                                                           Impl::setRecordingVolumeCallback, &request));
  if (!request.operation) impl_->requests.pop_back();
}

void PulseAudioBackend::setRecordingMuted(uint32_t stream, bool muted) {
  if (!impl_->context || !impl_->mainloop) return;
  MainloopLock lock(impl_->mainloop.get());
  const Operation operation(
      pulseSystem()->pa_context_set_source_output_mute(impl_->context.get(), stream, muted, nullptr, nullptr));
}

}  // namespace HoloNight::System
