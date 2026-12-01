/*
  optolink.cpp - Connect Viessmann heating devices via Optolink to ESPhome

  Copyright (C) 2023  Philipp Danner

  This program is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 3 of the License, or
  (at your option) any later version.

  This program is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "vitoconnect.h"

namespace esphome {
namespace vitoconnect {

static const char *TAG = "vitoconnect";

void VitoConnect::setup() {

    this->check_uart_settings(4800, 2, uart::UART_CONFIG_PARITY_EVEN, 8);

    ESP_LOGD(TAG, "Starting optolink with protocol: %s", this->protocol.c_str());
    if (this->protocol.compare("P300") == 0) {
        _optolink = new OptolinkP300(this);
    } else if (this->protocol.compare("KW") == 0) {
        _optolink = new OptolinkKW(this);
    } else {
      ESP_LOGW(TAG, "Unknown protocol.");
    }

    if (_optolink) {

      _scheduler.set_transport(_optolink);
      _scheduler.on_log([](bool warning, const char* message, uint16_t address, unsigned detail) {
        if (warning) {
          ESP_LOGW(TAG, "%s: address 0x%04X, detail %u", message, address, detail);
        } else {
          ESP_LOGD(TAG, "%s: address 0x%04X, detail %u", message, address, detail);
        }
      });
      _optolink->onData(&TransactionScheduler<Optolink, MAX_DP_LENGTH>::on_data);
      _optolink->onError(&TransactionScheduler<Optolink, MAX_DP_LENGTH>::on_error);
      
      // set initial state
      _optolink->begin();

    } else {
      ESP_LOGW(TAG, "Not able to initialize VitoConnect");
    }
}

void VitoConnect::register_datapoint(Datapoint *datapoint) {
    ESP_LOGD(TAG, "Adding datapoint with address %x and length %d", datapoint->getAddress(), datapoint->getLength());
    _scheduler.register_datapoint(datapoint);
}

void VitoConnect::loop() {
    if (!_optolink) return;
    _optolink->loop();
    _scheduler.tick(millis());
}

void VitoConnect::update() {
    _scheduler.request_poll();
}

void VitoConnect::onError(std::function<void(uint8_t, Datapoint*)> callback) {
    _scheduler.on_error(callback);
}

}  // namespace vitoconnect
}  // namespace esphome
