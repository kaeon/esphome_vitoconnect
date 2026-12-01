#pragma once
#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>
#include <cassert>
#include <initializer_list>
extern uint32_t fake_millis;
inline uint32_t millis() { return fake_millis; }
#define ESP_LOGD(...) do {} while (0)
#define ESP_LOGW(...) do {} while (0)
namespace esphome { namespace uart {
enum UARTParityOptions { UART_CONFIG_PARITY_EVEN };
class UARTDevice {
 public:
  void check_uart_settings(int, int, UARTParityOptions, int) {}
  std::deque<uint8_t> rx;
  std::vector<std::vector<uint8_t>> tx;
  size_t available() { return rx.size(); }
  uint8_t peek() { assert(!rx.empty()); return rx.front(); }
  uint8_t read() { auto b = peek(); rx.pop_front(); return b; }
  void write_array(const uint8_t* data, size_t len) { tx.emplace_back(data, data + len); }
  void flush() {}
  void feed(std::initializer_list<uint8_t> data) { rx.insert(rx.end(), data.begin(), data.end()); }
};
} }
#define ESP_LOGE(...) do {} while (0)
#define ESP_LOGI(...) do {} while (0)
