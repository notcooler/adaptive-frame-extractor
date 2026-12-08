#include "frame_extractor/config.hpp"
#include "frame_extractor/detail/exif_writer.hpp"
#include "frame_extractor/telemetry.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <filesystem>
#include <optional>
#include <tuple>
#include <string>
#include <vector>

namespace fe = frame_extractor;
using Catch::Approx;
using Bytes = std::vector<std::uint8_t>;

namespace {

// --- protobuf builders -----------------------------------------------------

Bytes varint(std::uint64_t value) {
  Bytes out;
  do {
    std::uint8_t byte = value & 0x7FU;
    value >>= 7U;
    out.push_back(value != 0U ? static_cast<std::uint8_t>(byte | 0x80U) : byte);
  } while (value != 0U);
  return out;
}

Bytes concat(std::initializer_list<Bytes> parts) {
  Bytes out;
  for (const auto& part : parts) {
    out.insert(out.end(), part.begin(), part.end());
  }
  return out;
}

Bytes key(std::uint32_t number, int wire) { return varint((number << 3U) | static_cast<unsigned>(wire)); }
Bytes lengthDelimited(std::uint32_t number, const Bytes& body) {
  return concat({key(number, 2), varint(body.size()), body});
}
Bytes text(std::uint32_t number, const std::string& value) {
  return lengthDelimited(number, Bytes{value.begin(), value.end()});
}
Bytes number(std::uint32_t field, std::uint64_t value) { return concat({key(field, 0), varint(value)}); }
Bytes real(std::uint32_t field, double value) {
  Bytes raw(8);
  std::memcpy(raw.data(), &value, 8);
  return concat({key(field, 1), raw});
}

// A Mini 5 Pro style sample: GPS message at 3-3-4-1, altitude in mm at 3-3-4-2.
Bytes miniSample(double latitude, double longitude, std::int64_t altitude_mm, bool with_time = true) {
  const Bytes gps = lengthDelimited(1, concat({number(1, 1), real(2, latitude), real(3, longitude)}));
  Bytes position = concat({gps, number(2, static_cast<std::uint64_t>(altitude_mm))});
  if (with_time) {
    position = concat({position, lengthDelimited(6, text(1, "2026-12-01 13:36:06.546"))});
  }
  const Bytes header = lengthDelimited(
      1,
      lengthDelimited(
          1, concat({text(1, "dvtm_Mini5Pro.proto"), text(5, "SERIAL123"), text(10, "FC9313")})));
  const Bytes body = lengthDelimited(
      3, concat({lengthDelimited(1, number(1, 47745)), lengthDelimited(3, lengthDelimited(4, position))}));
  return concat({header, body});
}

// --- EXIF read-back --------------------------------------------------------

struct ParsedExif {
  std::map<std::uint16_t, std::string> ifd0_text;
  std::map<std::uint16_t, std::string> gps_text;
  std::map<std::uint16_t, std::vector<double>> gps_rationals;
  std::map<std::uint16_t, std::string> exif_text;
  std::map<std::uint16_t, unsigned> gps_bytes;
};

struct Reader {
  const std::uint8_t* base;
  std::size_t size;
  bool little;
  unsigned u16(std::size_t at) const {
    return little ? (base[at] | (base[at + 1] << 8U)) : ((base[at] << 8U) | base[at + 1]);
  }
  std::uint32_t u32(std::size_t at) const {
    std::uint32_t v = 0;
    for (std::size_t i = 0; i < 4; ++i) {
      v = little ? (v | (static_cast<std::uint32_t>(base[at + i]) << (8U * i))) : ((v << 8U) | base[at + i]);
    }
    return v;
  }
};

template <typename Visit>
void walkIfd(const Reader& r, std::size_t ifd, Visit&& visit) {
  REQUIRE(ifd + 2 <= r.size);
  const unsigned count = r.u16(ifd);
  for (unsigned index = 0; index < count; ++index) {
    const std::size_t entry = ifd + 2 + 12U * index;
    REQUIRE(entry + 12 <= r.size);
    const auto tag = static_cast<std::uint16_t>(r.u16(entry));
    const unsigned type = r.u16(entry + 2);
    const std::uint32_t n = r.u32(entry + 4);
    const std::size_t unit = type == 5 ? 8U : type == 3 ? 2U : type == 4 ? 4U : 1U;
    const std::size_t total = unit * n;
    const std::size_t value = total <= 4U ? entry + 8 : r.u32(entry + 8);
    REQUIRE(value + total <= r.size);
    visit(tag, type, n, value);
  }
}

ParsedExif parseTiff(const std::uint8_t* data, std::size_t size) {
  REQUIRE(size > 8);
  Reader r{data, size, data[0] == 'I', };
  REQUIRE(r.u16(2) == 42U);
  ParsedExif parsed;
  std::size_t exif_ifd = 0;
  std::size_t gps_ifd = 0;
  const auto str = [&](std::size_t at, std::uint32_t n) {
    return std::string{reinterpret_cast<const char*>(data + at), n > 0 ? n - 1 : 0};
  };
  walkIfd(r, r.u32(4), [&](std::uint16_t tag, unsigned type, std::uint32_t n, std::size_t value) {
    if (tag == 0x8769) {
      exif_ifd = r.u32(value);
    } else if (tag == 0x8825) {
      gps_ifd = r.u32(value);
    } else if (type == 2) {
      parsed.ifd0_text[tag] = str(value, n);
    }
  });
  if (exif_ifd != 0) {
    walkIfd(r, exif_ifd, [&](std::uint16_t tag, unsigned type, std::uint32_t n, std::size_t value) {
      if (type == 2) {
        parsed.exif_text[tag] = str(value, n);
      }
    });
  }
  REQUIRE(gps_ifd != 0);
  walkIfd(r, gps_ifd, [&](std::uint16_t tag, unsigned type, std::uint32_t n, std::size_t value) {
    if (type == 2) {
      parsed.gps_text[tag] = str(value, n);
    } else if (type == 1) {
      parsed.gps_bytes[tag] = data[value];
    } else if (type == 5) {
      std::vector<double> values;
      for (std::uint32_t i = 0; i < n; ++i) {
        values.push_back(static_cast<double>(r.u32(value + 8U * i)) / static_cast<double>(r.u32(value + 8U * i + 4U)));
      }
      parsed.gps_rationals[tag] = values;
    }
  });
  return parsed;
}

ParsedExif readExif(fe::ImageFormat format, const Bytes& file) {
  switch (format) {
    case fe::ImageFormat::tiff:
      return parseTiff(file.data(), file.size());
    case fe::ImageFormat::jpg: {
      // SOI, optional JFIF, then APP1 "Exif\0\0".
      std::size_t at = 2;
      while (at + 4 < file.size() && file[at] == 0xFF) {
        const std::size_t length = (static_cast<std::size_t>(file[at + 2]) << 8U) | file[at + 3];
        if (file[at + 1] == 0xE1 && std::memcmp(&file[at + 4], "Exif\0\0", 6) == 0) {
          return parseTiff(&file[at + 10], length - 8U);
        }
        at += 2 + length;
      }
      FAIL("no Exif APP1 segment");
      break;
    }
    case fe::ImageFormat::png: {
      std::size_t at = 8;
      while (at + 12 <= file.size()) {
        const std::size_t length = (static_cast<std::size_t>(file[at]) << 24U) | (static_cast<std::size_t>(file[at + 1]) << 16U)
            | (static_cast<std::size_t>(file[at + 2]) << 8U) | file[at + 3];
        if (std::memcmp(&file[at + 4], "eXIf", 4) == 0) {
          return parseTiff(&file[at + 8], length);
        }
        at += 12 + length;
      }
      FAIL("no eXIf chunk");
      break;
    }
  }
  return {};
}

double degrees(const std::vector<double>& dms) { return dms[0] + dms[1] / 60.0 + dms[2] / 3600.0; }

fe::FrameTelemetry sampleTelemetry() {
  fe::FrameTelemetry telemetry;
  telemetry.make = "DJI";
  telemetry.model = "FC9313";
  telemetry.latitude = 51.772664;
  telemetry.longitude = -5.937411;
  telemetry.absolute_altitude = -12.771;
  telemetry.gps_date_time = "2026:12:01 13:36:06.546";
  return telemetry;
}

}  // namespace

TEST_CASE("DJI telemetry sample is decoded") {
  const auto bytes = miniSample(51.7733, 5.9372, -12771);
  const auto telemetry = fe::parseDjiTelemetrySample(bytes);
  REQUIRE(telemetry);
  CHECK(telemetry->hasPosition());
  CHECK(*telemetry->latitude == Approx(51.7733));
  CHECK(*telemetry->longitude == Approx(5.9372));
  CHECK(*telemetry->absolute_altitude == Approx(-12.771));
  CHECK(*telemetry->frame_number == 47745);
  CHECK(*telemetry->model == "FC9313");
  CHECK(*telemetry->serial_number == "SERIAL123");
  CHECK(*telemetry->gps_date_time == "2026:12:01 13:36:06.546");
}

TEST_CASE("DJI telemetry rejects data that is not a DJI sample") {
  CHECK_FALSE(fe::parseDjiTelemetrySample(Bytes{}));
  CHECK_FALSE(fe::parseDjiTelemetrySample(Bytes{0x08, 0x01}));
  // Truncated mid-field must not crash or invent a position.
  auto bytes = miniSample(51.0, 5.0, 1000);
  bytes.resize(bytes.size() / 2);
  const auto telemetry = fe::parseDjiTelemetrySample(bytes);
  CHECK((!telemetry || !telemetry->hasPosition()));
}

TEST_CASE("DJI telemetry without a GPS fix has no position") {
  CHECK_FALSE(fe::parseDjiTelemetrySample(miniSample(0.0, 0.0, 0))->hasPosition());
}

TEST_CASE("telemetry lookup picks the nearest sample") {
  std::vector<fe::FrameTelemetry> samples(3);
  samples[0].time_seconds = 0.0;
  samples[1].time_seconds = 1.0;
  samples[2].time_seconds = 2.0;
  const fe::DroneTelemetry telemetry{samples};
  CHECK(telemetry.nearest(-5.0)->time_seconds == 0.0);
  CHECK(telemetry.nearest(0.4)->time_seconds == 0.0);
  CHECK(telemetry.nearest(0.6)->time_seconds == 1.0);
  CHECK(telemetry.nearest(9.0)->time_seconds == 2.0);
  CHECK(telemetry.atIndex(2)->time_seconds == 2.0);
  CHECK(telemetry.atIndex(3) == nullptr);
  CHECK(fe::DroneTelemetry{}.nearest(1.0) == nullptr);
}

TEST_CASE("EXIF metadata is embedded in every image format") {
  const auto [format, extension, bit_depth] = GENERATE(
      std::tuple{fe::ImageFormat::jpg, ".jpg", CV_8UC3},
      std::tuple{fe::ImageFormat::png, ".png", CV_8UC3},
      std::tuple{fe::ImageFormat::png, ".png", CV_16UC3},
      std::tuple{fe::ImageFormat::tiff, ".tiff", CV_8UC3},
      std::tuple{fe::ImageFormat::tiff, ".tiff", CV_16UC3});
  cv::Mat image{48, 64, bit_depth, cv::Scalar{10, 20, 30}};
  cv::randu(image, 0, 200);
  std::vector<unsigned char> encoded;
  REQUIRE(cv::imencode(extension, image, encoded));
  const auto plain_size = encoded.size();

  const auto embedded = fe::detail::embedExif(format, encoded, sampleTelemetry());
  CHECK(embedded.size() > plain_size);

  // Still a valid image of the same size.
  const cv::Mat decoded = cv::imdecode(embedded, cv::IMREAD_UNCHANGED);
  REQUIRE_FALSE(decoded.empty());
  CHECK(decoded.size() == image.size());
  CHECK(decoded.type() == image.type());
  // Metadata must not change the pixels (JPEG is lossy, so compare with the plain file).
  CHECK(cv::norm(decoded, cv::imdecode(encoded, cv::IMREAD_UNCHANGED), cv::NORM_INF) == 0.0);

  const auto exif = readExif(format, Bytes{embedded.begin(), embedded.end()});
  CHECK(exif.ifd0_text.at(0x010F) == "DJI");
  CHECK(exif.ifd0_text.at(0x0110) == "FC9313");
  CHECK(exif.exif_text.at(0x9003) == "2026:12:01 13:36:06");
  CHECK(exif.exif_text.at(0x9291) == "546");
  CHECK(exif.gps_text.at(0x0001) == "N");
  CHECK(exif.gps_text.at(0x0003) == "W");
  CHECK(degrees(exif.gps_rationals.at(0x0002)) == Approx(51.772664).margin(1e-6));
  CHECK(degrees(exif.gps_rationals.at(0x0004)) == Approx(5.937411).margin(1e-6));
  CHECK(exif.gps_bytes.at(0x0005) == 1U);  // below sea level
  CHECK(exif.gps_rationals.at(0x0006).front() == Approx(12.771));
  CHECK(exif.gps_text.at(0x001D) == "2026:12:01");
  CHECK(exif.gps_rationals.at(0x0007).at(2) == Approx(6.546));
}

TEST_CASE("EXIF embedding leaves images alone without a position or when malformed") {
  cv::Mat image{16, 16, CV_8UC3, cv::Scalar{1, 2, 3}};
  std::vector<unsigned char> encoded;
  REQUIRE(cv::imencode(".png", image, encoded));
  CHECK(fe::detail::embedExif(fe::ImageFormat::png, encoded, fe::FrameTelemetry{}) == encoded);

  const std::vector<unsigned char> junk{1, 2, 3};
  for (const auto format : {fe::ImageFormat::jpg, fe::ImageFormat::png, fe::ImageFormat::tiff}) {
    CHECK(fe::detail::embedExif(format, junk, sampleTelemetry()) == junk);
  }
}

TEST_CASE("embed_drone_metadata config option") {
  CHECK_FALSE(fe::Config{}.output.embed_drone_metadata);
  const auto path = std::filesystem::temp_directory_path() / "fe_embed_metadata_test.yaml";
  {
    std::ofstream file{path};
    file << "output:\n  embed_drone_metadata: true\n";
  }
  const auto config = fe::loadConfig(path);
  std::filesystem::remove(path);
  CHECK(config.output.embed_drone_metadata);
  CHECK(fe::dumpConfigYaml(config).find("embed_drone_metadata: true") != std::string::npos);
}
