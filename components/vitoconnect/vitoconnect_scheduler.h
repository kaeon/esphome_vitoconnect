#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>
#include "vitoconnect_datapoint.h"

namespace esphome {
namespace vitoconnect {

// One request at a time; writes and their read-back form a transaction.
// Transport callbacks must complete asynchronously, exactly once per request.
template<typename Transport, size_t MaxLength> class TransactionScheduler {
 public:
  using ErrorHandler = std::function<void(uint8_t, Datapoint*)>;
  using LogHandler = std::function<void(bool, const char*, uint16_t, unsigned)>;

  void set_transport(Transport* transport) { transport_ = transport; }
  void register_datapoint(Datapoint* dp) { datapoints_.push_back(dp); }
  void on_error(ErrorHandler handler) { error_handler_ = handler; }
  void on_log(LogHandler handler) { log_handler_ = handler; }
  void request_poll() {
    // Coalesce overlapping polling cycles; never grow a queue of stale reads.
    if (remaining_ == 0) remaining_ = datapoints_.size();
  }

  void tick(uint32_t now) {
    if (!transport_) return;
    if (phase_ == Phase::VerifyPending) {
      if (active_->getLastUpdate() != generation_) {
        finish_attempt(false, nullptr, 0);
      } else if (transport_->read(active_->getAddress(), active_->getLength(), this)) {
        phase_ = Phase::Verify;
        return;
      } else {
        finish_attempt(false, nullptr, 0);
      }
    }
    if (phase_ != Phase::Idle) return;

    // Give polling a turn between attempts, even if writes keep arriving.
    if (prefer_read_ && schedule_poll()) return;
    if (recovery_) {
      Datapoint* dp = recovery_;
      recovery_ = nullptr;
      if (!dp->getLastUpdate() && start_read(dp)) return;
    }
    if (schedule_write(now)) return;
    schedule_poll();
  }

  static void on_data(uint8_t* data, uint8_t len, void* arg) {
    static_cast<TransactionScheduler*>(arg)->received(data, len);
  }
  static void on_error(uint8_t error, void* arg) {
    static_cast<TransactionScheduler*>(arg)->failed(error);
  }

 private:
  enum class Phase { Idle, Read, Write, VerifyPending, Verify };
  static constexpr unsigned MAX_ATTEMPTS = 3;
  static constexpr uint32_t RETRY_DELAY_MS = 500;
  Transport* transport_ = nullptr;
  std::vector<Datapoint*> datapoints_;
  size_t remaining_ = 0;
  size_t read_cursor_ = 0;
  size_t write_cursor_ = 0;
  Phase phase_ = Phase::Idle;
  Datapoint* active_ = nullptr;
  Datapoint* recovery_ = nullptr;
  uint32_t generation_ = 0;
  std::array<uint8_t, MaxLength> expected_{};
  bool prefer_read_ = false;
  ErrorHandler error_handler_;
  LogHandler log_handler_;

  void log(bool warning, const char* message, Datapoint* dp, unsigned detail = 0) {
    if (log_handler_) log_handler_(warning, message, dp->getAddress(), detail);
  }
  bool valid_length(Datapoint* dp) const {
    return dp->getLength() > 0 && dp->getLength() <= MaxLength;
  }
  bool start_read(Datapoint* dp) {
    if (!valid_length(dp)) {
      log(true, "Invalid read length", dp, dp->getLength());
      return false;
    }
    if (!transport_->read(dp->getAddress(), dp->getLength(), this)) return false;
    active_ = dp;
    phase_ = Phase::Read;
    return true;
  }
  bool schedule_poll() {
    while (remaining_ != 0) {
      Datapoint* dp = datapoints_[read_cursor_];
      if (valid_length(dp) && !start_read(dp)) return false;
      read_cursor_ = (read_cursor_ + 1) % datapoints_.size();
      --remaining_;
      if (phase_ == Phase::Read) {
        prefer_read_ = false;
        return true;
      }
    }
    return false;
  }
  bool schedule_write(uint32_t now) {
    for (size_t i = 0; i < datapoints_.size(); ++i) {
      size_t index = (write_cursor_ + i) % datapoints_.size();
      Datapoint* dp = datapoints_[index];
      if (!dp->getLastUpdate() || !dp->writeRetryReady(now, RETRY_DELAY_MS)) continue;
      if (!valid_length(dp)) {
        log(true, "Invalid write length; dropping request", dp, dp->getLength());
        dp->clearLastUpdate();
        continue;
      }
      expected_.fill(0);
      dp->encode(expected_.data(), dp->getLength());
      if (!transport_->write(dp->getAddress(), dp->getLength(), expected_.data(), this)) return false;
      active_ = dp;
      generation_ = dp->getLastUpdate();
      dp->recordWriteAttempt(now);
      phase_ = Phase::Write;
      write_cursor_ = (index + 1) % datapoints_.size();
      log(false, "Write attempt", dp, dp->getWriteAttempts());
      return true;
    }
    return false;
  }
  void received(uint8_t* data, uint8_t len) {
    if (!active_) return;
    if (phase_ == Phase::Write) {
      // A transport success callback means a validated protocol ACK, not a read-back.
      phase_ = Phase::VerifyPending;
      return;
    }
    if (phase_ == Phase::Verify) {
      const bool match = len == active_->getLength() &&
                         std::memcmp(data, expected_.data(), len) == 0;
      finish_attempt(match, data, len);
      return;
    }
    if (phase_ == Phase::Read) {
      Datapoint* dp = active_;
      active_ = nullptr;
      phase_ = Phase::Idle;
      if (!dp->getLastUpdate() && len == dp->getLength()) dp->decode(data, len, dp);
    }
  }
  void failed(uint8_t error) {
    if (!active_) return;
    Datapoint* dp = active_;
    log(true, "Optolink request error", dp, error);
    if (phase_ == Phase::Write || phase_ == Phase::Verify) {
      finish_attempt(false, nullptr, 0);
    } else {
      active_ = nullptr;
      phase_ = Phase::Idle;
    }
    if (error_handler_) error_handler_(error, dp);
  }
  void finish_attempt(bool match, uint8_t* data, uint8_t len) {
    Datapoint* dp = active_;
    active_ = nullptr;
    phase_ = Phase::Idle;
    prefer_read_ = true;
    // An older ACK/read-back must never clear a more recent user command.
    if (dp->getLastUpdate() != generation_) return;
    if (match) {
      dp->clearLastUpdate();
      log(false, "Write verified", dp);
      dp->decode(data, len, dp);
    } else if (dp->getWriteAttempts() >= MAX_ATTEMPTS) {
      dp->clearLastUpdate();
      log(true, "Write abandoned after maximum attempts", dp, MAX_ATTEMPTS);
      // Publish only the actual value, never the unconfirmed requested value.
      if (data && len == dp->getLength()) dp->decode(data, len, dp);
      else recovery_ = dp;
    } else {
      log(true, "Write not verified; retry scheduled", dp, dp->getWriteAttempts());
    }
  }
};

}  // namespace vitoconnect
}  // namespace esphome
