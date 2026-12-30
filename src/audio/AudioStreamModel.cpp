#include "AudioStreamModel.h"

namespace HoloNight::System {

namespace {
QString applicationKey(const AudioStream& stream) {
  if (!stream.application_id.trimmed().isEmpty()) return "id:" + stream.application_id.trimmed();
  if (!stream.process_binary.trimmed().isEmpty()) return "binary:" + stream.process_binary.trimmed();
  if (!stream.application.trimmed().isEmpty()) return "name:" + stream.application.trimmed();
  return "stream:" + QString::number(stream.id) + (stream.type == AudioStreamType::SourceOutput ? ":input" : "");
}

QString applicationName(const AudioStream& stream) {
  if (!stream.application.trimmed().isEmpty()) return stream.application.trimmed();
  if (!stream.process_binary.trimmed().isEmpty()) return stream.process_binary.trimmed();
  return stream.application_id.trimmed();
}
}  // namespace

AudioStreamModel::AudioStreamModel(QObject* parent) : QAbstractListModel(parent) {}

int AudioStreamModel::rowCount(const QModelIndex& parent) const {
  if (parent.isValid()) {
    return 0;
  }
  return static_cast<int>(streams_.size());
}

QVariant AudioStreamModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= static_cast<int>(streams_.size())) {
    return {};
  }
  const AudioStream& stream = streams_.at(index.row());
  switch (static_cast<Role>(role)) {
    case Role::StreamId:
      return stream.id;
    case Role::Name:
      return stream.name;
    case Role::Application:
      return stream.application;
    case Role::IconName:
      return stream.icon_name;
    case Role::Volume:
      return stream.volume;
    case Role::Muted:
      return stream.muted;
    case Role::ApplicationId:
      return stream.application_id;
    case Role::ProcessBinary:
      return stream.process_binary;
    case Role::CurrentDevice:
      return stream.device;
    case Role::Corked:
      return stream.corked;
    case Role::Internal:
      return stream.internal;
    case Role::HasVolume:
      return stream.has_volume;
    case Role::VolumeWritable:
      return stream.volume_writable;
    case Role::Movable:
      return stream.movable;
    case Role::ApplicationKey:
      return applicationKey(stream);
    case Role::ApplicationName:
      return applicationName(stream);
    default:
      return {};
  }
}

QHash<int, QByteArray> AudioStreamModel::roleNames() const {
  static const QHash<int, QByteArray> kRoles{
      {static_cast<int>(Role::StreamId), "streamId"},
      {static_cast<int>(Role::Name), "name"},
      {static_cast<int>(Role::Application), "application"},
      {static_cast<int>(Role::IconName), "iconName"},
      {static_cast<int>(Role::Volume), "volume"},
      {static_cast<int>(Role::Muted), "muted"},
      {static_cast<int>(Role::CurrentDevice), "currentDevice"},
      {static_cast<int>(Role::ApplicationId), "applicationId"},
      {static_cast<int>(Role::ProcessBinary), "processBinary"},
      {static_cast<int>(Role::Corked), "corked"},
      {static_cast<int>(Role::Internal), "internal"},
      {static_cast<int>(Role::HasVolume), "hasVolume"},
      {static_cast<int>(Role::VolumeWritable), "volumeWritable"},
      {static_cast<int>(Role::Movable), "movable"},
      {static_cast<int>(Role::ApplicationKey), "applicationKey"},
      {static_cast<int>(Role::ApplicationName), "applicationName"},
  };
  return kRoles;
}

QVariantList AudioStreamModel::rows() const {
  QVariantList result;
  const auto roles = roleNames();
  for (int row = 0; row < rowCount(); ++row) {
    QVariantMap values;
    for (auto it = roles.cbegin(); it != roles.cend(); ++it) {
      values.insert(QString::fromUtf8(it.value()), data(index(row), it.key()));
    }
    result.append(values);
  }
  return result;
}

void AudioStreamModel::applyAdd(const AudioStream& stream) {
  for (int row = 0; row < static_cast<int>(streams_.size()); ++row) {
    if (streams_.at(row).id == stream.id) {
      streams_.replace(row, stream);
      const QModelIndex idx = index(row);
      emit dataChanged(idx, idx);
      return;
    }
  }

  const int row = static_cast<int>(streams_.size());
  beginInsertRows(QModelIndex(), row, row);
  streams_.append(stream);
  endInsertRows();
}

void AudioStreamModel::applyChange(const AudioStream& stream) {
  for (int row = 0; row < static_cast<int>(streams_.size()); ++row) {
    if (streams_.at(row).id == stream.id) {
      streams_.replace(row, stream);
      const QModelIndex idx = index(row);
      emit dataChanged(idx, idx);
      return;
    }
  }
  applyAdd(stream);
}

void AudioStreamModel::applyRemove(uint32_t stream_id) {
  for (int row = 0; row < static_cast<int>(streams_.size()); ++row) {
    if (streams_.at(row).id == stream_id) {
      beginRemoveRows(QModelIndex(), row, row);
      streams_.removeAt(row);
      endRemoveRows();
      return;
    }
  }
}

void AudioStreamModel::clear() {
  beginResetModel();
  streams_.clear();
  endResetModel();
}

}  // namespace HoloNight::System
