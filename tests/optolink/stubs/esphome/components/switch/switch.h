#pragma once
#include <cstddef>
#include <cassert>
#include <string>
#include "esphome/components/uart/uart.h"
namespace esphome { namespace switch_ {
class Switch {
 public:
  virtual ~Switch() = default;
  virtual void write_state(bool) = 0;
  void publish_state(bool value) { state = inverted ? !value : value; ++publications; }
  bool state = false, inverted = false;
  unsigned publications = 0;
};
} }
