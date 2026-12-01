#pragma once
#include <cstdint>
namespace esphome {
class PollingComponent {
 public:
  explicit PollingComponent(uint32_t) {}
  virtual ~PollingComponent() = default;
  virtual void setup() {}
  virtual void loop() {}
  virtual void update() {}
};
}
