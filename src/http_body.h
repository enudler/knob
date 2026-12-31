#pragma once

#include <Arduino.h>
#include <HTTPClient.h>

#include <algorithm>

// Reads an HTTP body (chunked or not) into `out`, which may be a std::string or
// a std::vector<uint8_t>. Fails if it is larger than `max_bytes`, cut short, or
// still arriving after `max_ms`, so a broken or hostile device cannot exhaust
// memory or hold the network task.
template <typename Buffer>
bool read_http_body(HTTPClient& http, Buffer& out, size_t max_bytes, uint32_t max_ms) {
  class Sink : public Stream {
   public:
    Sink(Buffer& out, size_t max_bytes, uint32_t max_ms)
        : out_(out), max_(max_bytes), max_ms_(max_ms), start_(millis()) {}
    size_t write(uint8_t b) override { return write(&b, 1); }
    size_t write(const uint8_t* data, size_t size) override {
      if (out_.size() + size > max_ || millis() - start_ > max_ms_) return 0;
      out_.insert(out_.end(), data, data + size);
      return size;
    }
    int available() override { return 0; }
    int read() override { return -1; }
    int peek() override { return -1; }

   private:
    Buffer& out_;
    size_t max_;
    uint32_t max_ms_;
    uint32_t start_;
  };

  out.clear();
  const int expected = http.getSize();  // -1 when chunked
  if (expected > static_cast<int>(max_bytes)) return false;
  if (expected > 0) out.reserve(expected);
  Sink sink(out, max_bytes, max_ms);
  const int written = http.writeToStream(&sink);
  return written >= 0 && (expected < 0 || out.size() == static_cast<size_t>(expected));
}
