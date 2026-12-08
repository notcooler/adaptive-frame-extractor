#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace frame_extractor {

// Per-frame metadata recorded by a DJI drone in the video's "djmd" timed
// metadata track. Only values the track carries are set.
struct FrameTelemetry {
  // Presentation time of the sample in the container's timeline.
  double time_seconds{};
  std::optional<std::int64_t> frame_number{};
  // WGS-84 degrees; both are set together.
  std::optional<double> latitude{};
  std::optional<double> longitude{};
  // Metres above mean sea level, negative below.
  std::optional<double> absolute_altitude{};
  // UTC "YYYY:MM:DD HH:MM:SS[.fff]".
  std::optional<std::string> gps_date_time{};
  std::optional<std::string> make{};
  std::optional<std::string> model{};
  std::optional<std::string> serial_number{};

  [[nodiscard]] bool hasPosition() const {
    return latitude.has_value() && longitude.has_value();
  }
};

// Decodes one protobuf sample of a DJI "djmd" track. Returns nullopt when the
// bytes are not a recognised DJI sample. time_seconds is left at zero.
[[nodiscard]] std::optional<FrameTelemetry> parseDjiTelemetrySample(
    std::span<const std::uint8_t> sample);

// Telemetry for a whole video, ordered by time.
class DroneTelemetry final {
 public:
  DroneTelemetry() = default;
  explicit DroneTelemetry(std::vector<FrameTelemetry> samples);

  // Reads the djmd track of an MP4/MOV file. Returns nullopt when the file has
  // no such track or it holds no GPS position. Throws on I/O errors.
  [[nodiscard]] static std::optional<DroneTelemetry> load(
      const std::filesystem::path& video);

  // The sample closest in time to the given container timestamp.
  [[nodiscard]] const FrameTelemetry* nearest(double time_seconds) const;
  // The sample at a zero-based frame index, used when timestamps are missing.
  [[nodiscard]] const FrameTelemetry* atIndex(std::int64_t index) const;

  [[nodiscard]] std::size_t size() const noexcept { return samples_.size(); }
  [[nodiscard]] bool empty() const noexcept { return samples_.empty(); }
  [[nodiscard]] const std::vector<FrameTelemetry>& samples() const noexcept {
    return samples_;
  }

 private:
  std::vector<FrameTelemetry> samples_;
};

}  // namespace frame_extractor
