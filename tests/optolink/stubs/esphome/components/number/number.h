#pragma once
#include <cstddef>
#include <cassert>
#include <cmath>
#include <string>
#include "esphome/components/uart/uart.h"
namespace esphome { namespace number {
struct NumberTraits {
  float min = 3, max = 37, step = 1;
  float get_min_value() const { return min; }
  float get_max_value() const { return max; }
  float get_step() const { return step; }
};
class Number {
 public:
  virtual ~Number() = default;
  virtual void control(float) = 0;
  void publish_state(float value) { state = value; ++publications; }
  NumberTraits traits;
  float state = NAN;
  unsigned publications = 0;
};
} }
