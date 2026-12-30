#pragma once

#include <QString>
#include <QVariantMap>

#include <cstdint>

namespace HoloNight::System {

enum class AudioDeviceType : uint8_t { Sink, Source };

enum class AudioStreamType : uint8_t { SinkInput, SourceOutput };

enum class AudioHealthState : uint8_t { Connected, Reconnecting, Failed };

struct AudioDevice {
  uint32_t id{0};
  QString name;
  QString description;
  QString display_name;
  QString raw_description;
  QString vendor_name;
  QString product_name;
  QString port_name;
  QString port_description;
  QString form_factor;
  uint8_t volume{0};
  bool muted{false};
  bool is_default{false};
  AudioDeviceType type{AudioDeviceType::Sink};
  QString bus_type;
  uint8_t channel_count{0};
  uint32_t sample_rate{0};
  QString codec;
  QString icon_name;
  uint32_t card_id{UINT32_MAX};
  uint32_t monitor_of_sink{UINT32_MAX};
  QString bus;
  QString connector;
  QString location;
  QString monitor_name;
  int port_type{0};
  int availability{0};  // PulseAudio: unknown, unavailable, available
  bool stereo_test{false};
};

struct AudioStream {
  uint32_t id{0};
  QString name;
  QString application;
  QString icon_name;
  uint32_t device{0};
  uint8_t volume{0};
  bool muted{false};
  AudioStreamType type{AudioStreamType::SinkInput};
  QString application_id;
  QString process_binary;
  bool corked{false};
  bool internal{false};
  bool has_volume{true};
  bool volume_writable{true};
  bool movable{true};
};

}  // namespace HoloNight::System
