#include "AudioController.h"

#include "PulseAudioBackend.h"

#include <QCoreApplication>

namespace HoloNight::System {

AudioController::AudioController(QObject* parent) : AudioController(std::make_unique<PulseAudioBackend>(), parent) {}

AudioController::AudioController(std::unique_ptr<AudioBackend> backend, QObject* parent)
    : QObject(parent),
      outputs_(new AudioDeviceModel(this)),
      inputs_(new AudioDeviceModel(this)),
      playback_streams_(new AudioStreamModel(this)),
      recording_streams_(new AudioStreamModel(this)),
      backend_(std::move(backend)) {
  connectModels();
}

AudioController::AudioController([[maybe_unused]] SkipInitTag tag, QObject* parent)
    : QObject(parent),
      outputs_(new AudioDeviceModel(this)),
      inputs_(new AudioDeviceModel(this)),
      playback_streams_(new AudioStreamModel(this)),
      recording_streams_(new AudioStreamModel(this)) {
  connectModels();
}

void AudioController::connectModels() {
  for (auto* model :
       {static_cast<QAbstractItemModel*>(inputs_), static_cast<QAbstractItemModel*>(outputs_),
        static_cast<QAbstractItemModel*>(playback_streams_), static_cast<QAbstractItemModel*>(recording_streams_)}) {
    connect(model, &QAbstractItemModel::dataChanged, this, &AudioController::refreshRoutes);
    connect(model, &QAbstractItemModel::rowsInserted, this, &AudioController::refreshRoutes);
    connect(model, &QAbstractItemModel::rowsRemoved, this, &AudioController::refreshRoutes);
    connect(model, &QAbstractItemModel::modelReset, this, &AudioController::refreshRoutes);
  }
}

AudioController::~AudioController() {
  if (backend_ != nullptr) {
    backend_->stop();
  }
  QCoreApplication::removePostedEvents(this);
}

void AudioController::start() {
  if (started_) {
    return;
  }
  started_ = true;

  if (backend_ == nullptr) {
    return;
  }

  connect(backend_.get(), &AudioBackend::availableChanged, this, &AudioController::setAvailable);
  connect(backend_.get(), &AudioBackend::healthStateChanged, this, &AudioController::setHealthState);
  connect(backend_.get(), &AudioBackend::deviceAdded, this, &AudioController::onDeviceAdded);
  connect(backend_.get(), &AudioBackend::deviceChanged, this, &AudioController::onDeviceChanged);
  connect(backend_.get(), &AudioBackend::sinkRemoved, this, &AudioController::onSinkRemoved);
  connect(backend_.get(), &AudioBackend::sourceRemoved, this, &AudioController::onSourceRemoved);
  connect(backend_.get(), &AudioBackend::streamAdded, this, &AudioController::onStreamAdded);
  connect(backend_.get(), &AudioBackend::streamRemoved, this, &AudioController::onStreamRemoved);
  connect(backend_.get(), &AudioBackend::streamRemovedByType, this, &AudioController::onStreamRemovedByType);
  connect(backend_.get(), &AudioBackend::streamChanged, this, &AudioController::onStreamChanged);
  connect(backend_.get(), &AudioBackend::inputLevelChanged, this, &AudioController::applyInputLevel);

  connect(backend_.get(), &AudioBackend::cardChanged, this, [this](const QVariantMap& card) {
    cards_.removeIf([&](const auto& value) { return value.toMap().value("id") == card.value("id"); });
    cards_.append(card);
    emit cardsChanged();
  });
  connect(backend_.get(), &AudioBackend::cardRemoved, this, [this](uint32_t id) {
    cards_.removeIf([&](const auto& value) { return value.toMap().value("id").toUInt() == id; });
    emit cardsChanged();
  });
  connect(backend_.get(), &AudioBackend::moveFailed, this, &AudioController::moveFailed);
  backend_->start();
}

void AudioController::setVolume(int percent) {
  if (backend_ == nullptr || default_output_id_ == kInvalidId) {
    return;
  }
  backend_->setDeviceVolume(default_output_id_, percent);
}

void AudioController::setDefaultOutput(uint32_t idx) {
  if (backend_ != nullptr) {
    for (const auto& row : outputs_->rows()) {
      if (row.toMap().value("deviceId").toUInt() == idx) {
        setDefaultOutputByName(row.toMap().value("name").toString());
        return;
      }
    }
    backend_->setDefaultOutput(idx);
  }
}

void AudioController::setDefaultInput(uint32_t idx) {
  if (backend_ != nullptr) {
    for (const auto& row : inputs_->rows()) {
      if (row.toMap().value("deviceId").toUInt() == idx) {
        setDefaultInputByName(row.toMap().value("name").toString());
        return;
      }
    }
    backend_->setDefaultInput(idx);
  }
}

void AudioController::setDefaultOutputByName(const QString& name) {
  if (backend_ != nullptr) {
    for (const auto& row : outputs_->rows()) {
      if (row.toMap().value("name") == name && !row.toMap().value("selectable").toBool()) return;
    }
    backend_->setDefaultOutputByName(name);
  }
}

void AudioController::setDefaultInputByName(const QString& name) {
  if (backend_ != nullptr) {
    for (const auto& row : inputs_->rows()) {
      if (row.toMap().value("name") == name && !row.toMap().value("selectable").toBool()) return;
    }
    backend_->setDefaultInputByName(name);
  }
}

void AudioController::setDeviceVolume(uint32_t idx, int percent) {
  if (backend_ != nullptr) {
    backend_->setDeviceVolume(idx, percent);
  }
}

void AudioController::setDeviceMuted(uint32_t idx, bool muted) {
  if (backend_ != nullptr) {
    backend_->setDeviceMuted(idx, muted);
  }
}

void AudioController::setDefaultOutputMuted(bool muted) {
  if (backend_ == nullptr || default_output_id_ == kInvalidId) {
    return;
  }
  backend_->setDeviceMuted(default_output_id_, muted);
}

void AudioController::setInputDeviceVolume(uint32_t idx, int percent) {
  if (backend_ != nullptr) {
    backend_->setSourceVolume(idx, percent);
  }
}

void AudioController::setInputDeviceMuted(uint32_t idx, bool muted) {
  if (backend_ != nullptr) {
    backend_->setSourceMuted(idx, muted);
  }
}

void AudioController::setStreamVolume(uint32_t idx, int percent) {
  if (backend_ != nullptr) {
    backend_->setStreamVolume(idx, percent);
  }
}

void AudioController::setStreamMuted(uint32_t idx, bool muted) {
  if (backend_ != nullptr) {
    backend_->setStreamMuted(idx, muted);
  }
}

void AudioController::moveStreamToOutput(uint32_t stream_idx, uint32_t sink_idx) {
  if (backend_ != nullptr) {
    backend_->moveStreamToDevice(stream_idx, sink_idx);
  }
}

void AudioController::moveStreamToInput(uint32_t stream_idx, uint32_t source_idx) {
  if (backend_ != nullptr) {
    backend_->moveStreamToSource(stream_idx, source_idx);
  }
}

void AudioController::setRecordingVolume(uint32_t id, int percent) {
  if (backend_) backend_->setRecordingVolume(id, percent);
}

void AudioController::setRecordingMuted(uint32_t id, bool muted) {
  if (backend_) backend_->setRecordingMuted(id, muted);
}

void AudioController::refreshRoutes() {
  QVariantList next;
  for (bool recording : {false, true}) {
    const auto devices = (recording ? inputs_ : outputs_)->rows();
    const auto streams = (recording ? recording_streams_ : playback_streams_)->rows();
    for (const auto& value : streams) {
      auto route = value.toMap();
      if (route.value("internal").toBool() || route.value("corked").toBool()) continue;
      route["recording"] = recording;
      for (const auto& device : devices) {
        const auto endpoint = device.toMap();
        if (endpoint.value("deviceId") != route.value("currentDevice")) continue;
        route["endpoint"] = endpoint;
        route["different"] = !endpoint.value("isDefault").toBool();
        break;
      }
      if (recording && !route.contains("endpoint")) continue;
      next.append(route);
    }
  }
  if (next == routes_) return;
  routes_ = next;
  emit routesChanged();
}

void AudioController::startInputLevelMonitoring() {
  ++input_level_monitoring_users_;
  if (backend_ != nullptr && input_level_monitoring_users_ == 1) {
    backend_->startInputLevelMonitor();
  }
}

void AudioController::stopInputLevelMonitoring() {
  if (input_level_monitoring_users_ == 0) {
    return;
  }
  --input_level_monitoring_users_;
  if (backend_ != nullptr && input_level_monitoring_users_ == 0) {
    backend_->stopInputLevelMonitor();
  }
}

void AudioController::applyVolume(int value) {
  if (volume_ == value) {
    return;
  }
  volume_ = value;
  emit volumeChanged();
}

void AudioController::applyMuted(bool value) {
  if (muted_ == value) {
    return;
  }
  muted_ = value;
  emit mutedChanged();
}

void AudioController::applyInputLevel(int value) {
  if (input_level_ == value) {
    return;
  }
  input_level_ = value;
  emit inputLevelChanged(input_level_);
}

void AudioController::setAvailable(bool value) {
  if (!value) {
    cards_.clear();
    emit cardsChanged();
    outputs_->clear();
    inputs_->clear();
    if (default_output_id_ != kInvalidId) {
      default_output_id_ = kInvalidId;
      emit defaultOutputIdChanged();
    }
    applyInputLevel(0);
    playback_streams_->clear();
    recording_streams_->clear();
  }
  if (available_ == value) {
    return;
  }
  available_ = value;
  emit availableChanged();
}

void AudioController::onDeviceAdded(const AudioDevice& device) {
  AudioDeviceModel* model = (device.type == AudioDeviceType::Sink) ? outputs_ : inputs_;
  model->applyAdd(device);
  if (device.is_default) {
    applyDefaultDeviceState(device);
  }
}

void AudioController::onDeviceChanged(const AudioDevice& device) {
  AudioDeviceModel* model = (device.type == AudioDeviceType::Sink) ? outputs_ : inputs_;
  model->applyChange(device);
  if (device.type == AudioDeviceType::Sink && !device.is_default && device.id == default_output_id_) {
    default_output_id_ = kInvalidId;
    emit defaultOutputIdChanged();
  }
  if (device.is_default) {
    applyDefaultDeviceState(device);
  }
}

void AudioController::onSinkRemoved(uint32_t idx) {
  outputs_->applyRemove(idx);
  if (idx == default_output_id_) {
    default_output_id_ = kInvalidId;
    emit defaultOutputIdChanged();
  }
}

void AudioController::onSourceRemoved(uint32_t idx) { inputs_->applyRemove(idx); }

void AudioController::onStreamAdded(const AudioStream& stream) {
  AudioStreamModel* model = (stream.type == AudioStreamType::SinkInput) ? playback_streams_ : recording_streams_;
  model->applyAdd(stream);
}

void AudioController::onStreamChanged(const AudioStream& stream) {
  AudioStreamModel* model = (stream.type == AudioStreamType::SinkInput) ? playback_streams_ : recording_streams_;
  model->applyChange(stream);
}

void AudioController::onStreamRemoved(uint32_t idx) {
  playback_streams_->applyRemove(idx);
  recording_streams_->applyRemove(idx);
}

void AudioController::onStreamRemovedByType(AudioStreamType type, uint32_t idx) {
  AudioStreamModel* model = type == AudioStreamType::SinkInput ? playback_streams_ : recording_streams_;
  model->applyRemove(idx);
}

void AudioController::setHealthState(AudioHealthState value) {
  if (health_state_ == value) {
    return;
  }
  health_state_ = value;
  emit healthStateChanged();
}

void AudioController::applyDefaultDeviceState(const AudioDevice& device) {
  if (device.type == AudioDeviceType::Sink) {
    if (default_output_id_ != device.id) {
      default_output_id_ = device.id;
      emit defaultOutputIdChanged();
    }
    applyVolume(device.volume);
    applyMuted(device.muted);
  }
}

}  // namespace HoloNight::System
