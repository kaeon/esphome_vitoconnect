/* VitoWiFi

Copyright 2019 Bert Melis

Permission is hereby granted, free of charge, to any person obtaining a
copy of this software and associated documentation files (the
"Software"), to deal in the Software without restriction, including
without limitation the rights to use, copy, modify, merge, publish,
distribute, sublicense, and/or sell copies of the Software, and to
permit persons to whom the Software is furnished to do so, subject to
the following conditions:

The above copyright notice and this permission notice shall be included
in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

*/

#include "vitoconnect_optolink.h"

namespace esphome {
namespace vitoconnect {

Optolink::Optolink(uart::UARTDevice* uart) :
  _uart(uart),
  _queue(VITOWIFI_MAX_QUEUE_LENGTH),
  _onData(nullptr),
  _onError(nullptr) {}

Optolink::~Optolink() {
  // nothing to do
}

void Optolink::onData(void (*callback)(uint8_t* data, uint8_t len)) {
  _onData = nullptr;
  _onDataSimple = callback;
}

void Optolink::onData(OnDataArgCallback callback) {
  _onDataSimple = nullptr;
  _onData = callback;
}

void Optolink::onError(void (*callback)(uint8_t error)) {
  _onError = nullptr;
  _onErrorSimple = callback;
}

void Optolink::onError(OnErrorArgCallback callback) {
  _onErrorSimple = nullptr;
  _onError = callback;
}

bool Optolink::read(uint16_t address, uint8_t length, void* arg) {
  if (length == 0 || length > MAX_DP_LENGTH) return false;
  const bool empty = _queue.size() == 0;
  if (!_queue.push(OptolinkDP(address, length, false, nullptr, arg))) return false;
  if (empty) _requestStarted = millis();
  return true;
}

bool Optolink::write(uint16_t address, uint8_t length, uint8_t* data, void* arg) {
  if (!data || length == 0 || length > MAX_DP_LENGTH) return false;
  const bool empty = _queue.size() == 0;
  if (!_queue.push(OptolinkDP(address, length, true, data, arg))) return false;
  if (empty) _requestStarted = millis();
  return true;
}

bool Optolink::_requestTimedOut() const {
  // Absolute deadline: incoming noise, repeated reset attempts and ENQ bytes cannot extend it.
  return _queue.size() > 0 && static_cast<uint32_t>(millis() - _requestStarted) >= 5000UL;
}

void Optolink::_tryOnData(uint8_t* data, uint8_t len) {
  OptolinkDP* dp = _queue.front();
  if (!dp) return;
  if (_onData) _onData(data, len, dp->arg);
  else if (_onDataSimple) _onDataSimple(data, len);
  _queue.pop();
  _requestStarted = millis();
}

void Optolink::_tryOnError(uint8_t error) {
  OptolinkDP* dp = _queue.front();
  if (!dp) return;
  if (_onError) _onError(error, dp->arg);
  else if (_onErrorSimple) _onErrorSimple(error);
  _queue.pop();
  _requestStarted = millis();
}

}  // namespace vitoconnect
}  // namespace esphome
