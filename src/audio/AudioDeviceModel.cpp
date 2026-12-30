#include "AudioDeviceModel.h"

#include <algorithm>

namespace HoloNight::System {

namespace {
QString details(const AudioDevice& dev) {
  QStringList parts;
  if (dev.bus == "usb" || dev.bus == "bluetooth") {
    QString vendor = dev.vendor_name.section(',', 0, 0).trimmed();
    if (!vendor.isEmpty() && !dev.display_name.startsWith(vendor, Qt::CaseInsensitive)) parts << vendor;
    parts << (dev.bus == "bluetooth" ? "Bluetooth" : dev.form_factor == "headset" ? "USB receiver" : "USB");
  } else if (dev.connector == "HDMI" || dev.connector == "S/PDIF") {
    parts << dev.connector;
  } else if (dev.form_factor == "internal" || dev.display_name == "Built-in audio") {
    if (dev.display_name != "Built-in audio") parts << "Built-in audio";
  } else if (!dev.port_description.isEmpty() && dev.port_description != dev.display_name) {
    parts << dev.port_description;
  }
  if (dev.availability == 1)
    parts << "Jack unavailable";
  else if (dev.channel_count == 1)
    parts << "Mono";
  else if (dev.channel_count == 2)
    parts << "Stereo";
  else if (dev.channel_count > 2)
    parts << QString::number(dev.channel_count) + " channels";
  return parts.join(" · ");
}

QList<int> changedRoles(const AudioDevice& previous, const AudioDevice& current) {
  QList<int> roles;
  const auto append_if_changed = [&roles](bool changed, AudioDeviceModel::Role role) {
    if (changed) {
      roles.append(static_cast<int>(role));
    }
  };
  append_if_changed(previous.id != current.id, AudioDeviceModel::Role::DeviceId);
  append_if_changed(previous.name != current.name, AudioDeviceModel::Role::Name);
  append_if_changed(previous.description != current.description, AudioDeviceModel::Role::Description);
  append_if_changed(previous.display_name != current.display_name, AudioDeviceModel::Role::DisplayName);
  append_if_changed(previous.raw_description != current.raw_description, AudioDeviceModel::Role::RawDescription);
  append_if_changed(previous.vendor_name != current.vendor_name, AudioDeviceModel::Role::VendorName);
  append_if_changed(previous.product_name != current.product_name, AudioDeviceModel::Role::ProductName);
  append_if_changed(previous.port_name != current.port_name, AudioDeviceModel::Role::PortName);
  append_if_changed(previous.port_description != current.port_description, AudioDeviceModel::Role::PortDescription);
  append_if_changed(previous.form_factor != current.form_factor, AudioDeviceModel::Role::FormFactor);
  append_if_changed(previous.volume != current.volume, AudioDeviceModel::Role::Volume);
  append_if_changed(previous.muted != current.muted, AudioDeviceModel::Role::Muted);
  append_if_changed(previous.is_default != current.is_default, AudioDeviceModel::Role::IsDefault);
  append_if_changed(previous.bus_type != current.bus_type, AudioDeviceModel::Role::BusType);
  append_if_changed(previous.channel_count != current.channel_count, AudioDeviceModel::Role::ChannelCount);
  append_if_changed(previous.sample_rate != current.sample_rate, AudioDeviceModel::Role::SampleRate);
  append_if_changed(previous.codec != current.codec, AudioDeviceModel::Role::Codec);
  append_if_changed(previous.icon_name != current.icon_name, AudioDeviceModel::Role::IconName);
  append_if_changed(previous.card_id != current.card_id, AudioDeviceModel::Role::CardId);
  append_if_changed(previous.bus != current.bus, AudioDeviceModel::Role::Bus);
  append_if_changed(previous.connector != current.connector, AudioDeviceModel::Role::Connector);
  append_if_changed(previous.port_type != current.port_type, AudioDeviceModel::Role::PortType);
  append_if_changed(previous.availability != current.availability, AudioDeviceModel::Role::Availability);
  append_if_changed(previous.monitor_of_sink != current.monitor_of_sink, AudioDeviceModel::Role::MonitorOfSink);
  append_if_changed(previous.stereo_test != current.stereo_test, AudioDeviceModel::Role::StereoTest);
  append_if_changed(previous.monitor_name != current.monitor_name, AudioDeviceModel::Role::MonitorName);
  append_if_changed(previous.location != current.location, AudioDeviceModel::Role::Location);
  if (previous.availability != current.availability) roles.append(static_cast<int>(AudioDeviceModel::Role::Selectable));
  if (details(previous) != details(current)) roles.append(static_cast<int>(AudioDeviceModel::Role::Details));
  return roles;
}
}  // namespace

AudioDeviceModel::AudioDeviceModel(QObject* parent) : QAbstractListModel(parent) {}

int AudioDeviceModel::rowCount(const QModelIndex& parent) const {
  if (parent.isValid()) {
    return 0;
  }
  return static_cast<int>(devices_.size());
}

QVariant AudioDeviceModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= static_cast<int>(devices_.size())) {
    return {};
  }
  const AudioDevice& dev = devices_.at(index.row());
  switch (static_cast<Role>(role)) {
    case Role::DeviceId:
      return dev.id;
    case Role::Name:
      return dev.name;
    case Role::Description:
      return dev.description;
    case Role::DisplayName: {
      const auto count = std::ranges::count(devices_, dev.display_name, &AudioDevice::display_name);
      if (count < 2) return dev.display_name;
      const auto location = dev.location.isEmpty() ? dev.port_description : dev.location;
      const auto same = std::ranges::count_if(devices_, [&](const auto& other) {
        return other.display_name == dev.display_name && other.location == dev.location &&
               other.port_description == dev.port_description;
      });
      return dev.display_name + " · " + (location.isEmpty() || same > 1 ? QString::number(dev.id) : location);
    }
    case Role::RawDescription:
      return dev.raw_description;
    case Role::VendorName:
      return dev.vendor_name;
    case Role::ProductName:
      return dev.product_name;
    case Role::PortName:
      return dev.port_name;
    case Role::PortDescription:
      return dev.port_description;
    case Role::FormFactor:
      return dev.form_factor;
    case Role::Volume:
      return dev.volume;
    case Role::Muted:
      return dev.muted;
    case Role::IsDefault:
      return dev.is_default;
    case Role::BusType:
      return dev.bus_type;
    case Role::ChannelCount:
      return dev.channel_count;
    case Role::SampleRate:
      return dev.sample_rate;
    case Role::Codec:
      return dev.codec;
    case Role::IconName:
      return dev.icon_name;
    case Role::CardId:
      return dev.card_id;
    case Role::Bus:
      return dev.bus;
    case Role::Connector:
      return dev.connector;
    case Role::PortType:
      return dev.port_type;
    case Role::Availability:
      return dev.availability;
    case Role::MonitorOfSink:
      return dev.monitor_of_sink;
    case Role::StereoTest:
      return dev.stereo_test;
    case Role::MonitorName:
      return dev.monitor_name;
    case Role::Location:
      return dev.location;
    case Role::Details:
      return details(dev);
    case Role::Selectable:
      return dev.availability != 1;
    default:
      return {};
  }
}

QHash<int, QByteArray> AudioDeviceModel::roleNames() const {
  static const QHash<int, QByteArray> kRoles{
      {static_cast<int>(Role::DeviceId), "deviceId"},
      {static_cast<int>(Role::Name), "name"},
      {static_cast<int>(Role::Description), "description"},
      {static_cast<int>(Role::DisplayName), "displayName"},
      {static_cast<int>(Role::RawDescription), "rawDescription"},
      {static_cast<int>(Role::VendorName), "vendorName"},
      {static_cast<int>(Role::ProductName), "productName"},
      {static_cast<int>(Role::PortName), "portName"},
      {static_cast<int>(Role::PortDescription), "portDescription"},
      {static_cast<int>(Role::FormFactor), "formFactor"},
      {static_cast<int>(Role::Volume), "volume"},
      {static_cast<int>(Role::Muted), "muted"},
      {static_cast<int>(Role::IsDefault), "isDefault"},
      {static_cast<int>(Role::BusType), "busType"},
      {static_cast<int>(Role::ChannelCount), "channelCount"},
      {static_cast<int>(Role::SampleRate), "sampleRate"},
      {static_cast<int>(Role::Codec), "codec"},
      {static_cast<int>(Role::IconName), "iconName"},
      {static_cast<int>(Role::CardId), "cardId"},
      {static_cast<int>(Role::Bus), "bus"},
      {static_cast<int>(Role::Connector), "connector"},
      {static_cast<int>(Role::PortType), "portType"},
      {static_cast<int>(Role::Availability), "availability"},
      {static_cast<int>(Role::MonitorOfSink), "monitorOfSink"},
      {static_cast<int>(Role::StereoTest), "stereoTest"},
      {static_cast<int>(Role::MonitorName), "monitorName"},
      {static_cast<int>(Role::Location), "location"},
      {static_cast<int>(Role::Details), "details"},
      {static_cast<int>(Role::Selectable), "selectable"},
  };
  return kRoles;
}

QVariantList AudioDeviceModel::rows() const {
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

void AudioDeviceModel::applyAdd(const AudioDevice& device) {
  for (int row = 0; row < static_cast<int>(devices_.size()); ++row) {
    if (devices_.at(row).id == device.id) {
      const QList<int> roles = changedRoles(devices_.at(row), device);
      if (roles.isEmpty()) {
        return;
      }
      const bool renamed = devices_.at(row).display_name != device.display_name ||
                           devices_.at(row).location != device.location ||
                           devices_.at(row).port_description != device.port_description;
      devices_.replace(row, device);
      if (renamed) emit dataChanged(index(0), index(rowCount() - 1), {static_cast<int>(Role::DisplayName)});
      const QModelIndex idx = index(row);
      emit dataChanged(idx, idx, roles);
      refreshDefaultDevice();
      return;
    }
  }

  const int row = static_cast<int>(devices_.size());
  beginInsertRows(QModelIndex(), row, row);
  devices_.append(device);
  endInsertRows();
  if (std::ranges::count(devices_, device.display_name, &AudioDevice::display_name) > 1)
    emit dataChanged(index(0), index(row), {static_cast<int>(Role::DisplayName)});
  refreshDefaultDevice();
}

void AudioDeviceModel::applyChange(const AudioDevice& device) { applyAdd(device); }

void AudioDeviceModel::applyRemove(uint32_t device_id) {
  for (int row = 0; row < static_cast<int>(devices_.size()); ++row) {
    if (devices_.at(row).id == device_id) {
      beginRemoveRows(QModelIndex(), row, row);
      devices_.removeAt(row);
      endRemoveRows();
      if (!devices_.isEmpty()) emit dataChanged(index(0), index(rowCount() - 1), {static_cast<int>(Role::DisplayName)});
      refreshDefaultDevice();
      return;
    }
  }
}

void AudioDeviceModel::clear() {
  beginResetModel();
  devices_.clear();
  endResetModel();
  refreshDefaultDevice();
}

void AudioDeviceModel::refreshDefaultDevice() {
  QVariantMap next;
  for (const auto& row : rows()) {
    if (row.toMap().value("isDefault").toBool()) {
      next = row.toMap();
      break;
    }
  }

  if (next == default_device_) {
    return;
  }
  default_device_ = next;
  emit defaultDeviceChanged();
}

}  // namespace HoloNight::System
