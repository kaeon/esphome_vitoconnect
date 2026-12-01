#include <cassert>
#include <iostream>
#include <vector>
#include <algorithm>
#include "vitoconnect_scheduler.h"
#include "vitoconnect_optolinkKW.h"
#include "vitoconnect_optolinkP300.h"
#include "vitoconnect.h"
#include "number/vitoconnect_number.h"
#include "switch/vitoconnect_switch.h"

using namespace esphome::vitoconnect;
using esphome::uart::UARTDevice;
uint32_t fake_millis = 0;

struct FakeDP : Datapoint {
  uint8_t desired = 0, actual = 0;
  unsigned publications = 0;
  explicit FakeDP(uint16_t address) { setAddress(address); setLength(1); }
  void request(uint8_t value) { desired = value; mark_update(); }
  void encode(uint8_t* raw, uint8_t len) override { assert(len == 1); raw[0] = desired; }
  void decode(uint8_t* raw, uint8_t len, Datapoint*) override { assert(len == 1); actual = raw[0]; ++publications; }
};
struct FakeTransport {
  bool pending = false, writing = false, reject = false;
  uint16_t address = 0;
  uint8_t value = 0;
  void* arg = nullptr;
  unsigned writes = 0, reads = 0;
  bool read(uint16_t a, uint8_t len, void* cb) {
    assert(!pending && len == 1);
    if (reject) return false;
    pending = true; writing = false; address = a; arg = cb; ++reads; return true;
  }
  bool write(uint16_t a, uint8_t len, uint8_t* data, void* cb) {
    assert(!pending && len == 1);
    if (reject) return false;
    pending = true; writing = true; address = a; value = data[0]; arg = cb; ++writes; return true;
  }
  void answer(uint8_t v);
  void fail(uint8_t error = TIMEOUT);
};
using Scheduler = TransactionScheduler<FakeTransport, 9>;
void FakeTransport::answer(uint8_t v) { assert(pending); pending = false; Scheduler::on_data(&v, 1, arg); }
void FakeTransport::fail(uint8_t error) { assert(pending); pending = false; Scheduler::on_error(error, arg); }

void test_scheduler() {
  FakeTransport link; Scheduler s; FakeDP temp(0x2306), other(0x0810);
  s.set_transport(&link); s.register_datapoint(&temp); s.register_datapoint(&other);
  s.request_poll(); s.tick(0); assert(link.pending && !link.writing);
  temp.request(21); s.tick(1); assert(link.reads == 1 && link.writes == 0);
  link.answer(19); assert(temp.publications == 0); // Pending user request is not overwritten.
  s.tick(2); assert(link.writing && link.value == 21);
  s.tick(3); assert(link.writes == 1 && link.reads == 1);
  link.answer(0); assert(temp.publications == 0); // ACK alone is not confirmation.
  s.tick(4); assert(!link.writing && link.address == 0x2306);
  link.answer(21); assert(temp.actual == 21 && temp.getLastUpdate() == 0);
  s.tick(5); assert(!link.writing && link.address == 0x0810);
  link.answer(40); assert(other.actual == 40);
  s.tick(6); assert(!link.pending);
  // New requests in the same millisecond have distinct generations.
  temp.request(22); s.tick(10); link.answer(0); s.tick(10);
  auto old = temp.getLastUpdate(); temp.request(23); assert(temp.getLastUpdate() != old);
  link.answer(22); assert(temp.getLastUpdate() && temp.actual == 21);
  s.tick(10); assert(link.writing && link.value == 23);
  link.answer(0); s.tick(11); link.answer(23); assert(temp.actual == 23);
}
void test_failure_and_fairness() {
  FakeTransport link; Scheduler s; FakeDP temp(0x2306), other(0x0810);
  s.set_transport(&link); s.register_datapoint(&other); s.register_datapoint(&temp);
  temp.request(25); s.tick(0); assert(link.writing); link.fail(NACK);
  s.request_poll(); s.tick(1); assert(!link.writing && link.address == other.getAddress());
  link.answer(45); assert(other.actual == 45);
  s.tick(2); assert(!link.writing && link.address == temp.getAddress()); link.answer(20);
  s.tick(499); assert(!link.pending);
  s.tick(500); assert(link.writing); link.answer(0); s.tick(501); link.answer(20);
  s.tick(999); assert(!link.pending);
  s.tick(1000); assert(link.writing); link.fail();
  assert(temp.getLastUpdate() == 0 && link.writes == 3);
  s.tick(1001); assert(link.pending && !link.writing && link.address == temp.getAddress());
  link.answer(20); assert(temp.actual == 20);
  s.tick(9999); assert(!link.pending && link.writes == 3);
  s.request_poll(); s.request_poll(); s.tick(10000); link.answer(46);
  s.request_poll(); s.tick(10001); link.answer(20); s.tick(10002);
  assert(!link.pending && other.actual == 46);
  // A full/temporarily unavailable queue must not count as a sent attempt.
  temp.request(24); link.reject = true; s.tick(10003);
  assert(!link.pending && temp.getWriteAttempts() == 0);
  link.reject = false; s.tick(10004); assert(link.writing && link.value == 24);
  link.answer(0); s.tick(10005); link.answer(24); assert(temp.actual == 24);
}
void test_queue() {
  SimpleQueue<OptolinkDP> queue(2);
  uint8_t payload[] = {21, 42};
  assert(queue.push(OptolinkDP(0x2306, 2, true, payload, nullptr)));
  payload[0] = 99;
  assert(queue.front()->data[0] == 21 && queue.front()->data[1] == 42);
  assert(queue.push(OptolinkDP(0x0810, 1, false, nullptr, nullptr)));
  assert(!queue.push(OptolinkDP())); queue.pop();
  assert(queue.push(OptolinkDP(0x3306, 2, true, payload, nullptr)));
  SimpleQueue<OptolinkDP> copied(queue); queue.pop(); queue.pop();
  assert(copied.front()->address == 0x0810); copied.pop();
  assert(copied.front()->address == 0x3306 && copied.front()->data[0] == 99);
}
struct Result { unsigned successes = 0, errors = 0; uint8_t code = 0; std::vector<uint8_t> bytes; };
void received(uint8_t* data, uint8_t len, void* arg) {
  auto& r = *static_cast<Result*>(arg); ++r.successes; r.bytes.assign(data, data + len);
}
void failed(uint8_t error, void* arg) { auto& r = *static_cast<Result*>(arg); ++r.errors; r.code = error; }
// Exercise both callback signatures, replacement and clearing without function casts.
class CallbackTransport : public Optolink {
 public:
  explicit CallbackTransport(UARTDevice* uart) : Optolink(uart) {}
  void begin() override {}
  void loop() override {}
  void complete(uint8_t value) { _tryOnData(&value, 1); }
  void reject(uint8_t error) { _tryOnError(error); }
};
static Result simple_result;
void simple_received(uint8_t* data, uint8_t len) { received(data, len, &simple_result); }
void simple_failed(uint8_t error) { failed(error, &simple_result); }

void test_callback_overloads() {
  UARTDevice uart;
  CallbackTransport link(&uart);
  Result arg_result;
  simple_result = Result{};
  link.onData(simple_received);
  link.onError(simple_failed);
  assert(link.read(0x2306, 1, &arg_result));
  link.complete(21);
  assert(simple_result.successes == 1 && simple_result.bytes[0] == 21 && arg_result.successes == 0);
  assert(link.read(0x2306, 1, &arg_result));
  link.reject(NACK);
  assert(simple_result.errors == 1 && simple_result.code == NACK && arg_result.errors == 0);

  link.onData(received);
  link.onError(failed);
  assert(link.read(0x2306, 1, &arg_result));
  link.complete(22);
  assert(arg_result.successes == 1 && arg_result.bytes[0] == 22 && simple_result.successes == 1);
  assert(link.read(0x2306, 1, &arg_result));
  link.reject(TIMEOUT);
  assert(arg_result.errors == 1 && arg_result.code == TIMEOUT && simple_result.errors == 1);

  link.onData(simple_received);
  link.onError(simple_failed);
  assert(link.read(0x2306, 1, &arg_result));
  link.complete(23);
  assert(simple_result.successes == 2 && arg_result.successes == 1);
  assert(link.read(0x2306, 1, &arg_result));
  link.reject(CRC);
  assert(simple_result.errors == 2 && arg_result.errors == 1);

  link.onData(static_cast<OnDataArgCallback>(nullptr));
  link.onError(static_cast<void (*)(uint8_t)>(nullptr));
  assert(link.read(0x2306, 1, &arg_result));
  link.complete(24);
  assert(link.read(0x2306, 1, &arg_result));
  link.reject(TIMEOUT);
  assert(simple_result.successes == 2 && simple_result.errors == 2);
  assert(arg_result.successes == 1 && arg_result.errors == 1);
}

void test_kw() {
  UARTDevice uart; OptolinkKW link(&uart); Result r;
  fake_millis = 100; link.onData(received); link.onError(failed); link.begin();
  // An ENQ consumed without any request must not be used for an unacknowledged direct send.
  uart.feed({0x05}); link.loop();
  uint8_t value = 21; assert(link.write(0x2306, 1, &value, &r)); value = 99;
  link.loop(); assert(uart.tx.empty());
  uart.feed({0x05}); link.loop(); link.loop();
  assert(uart.tx.size() == 2 && uart.tx[0] == std::vector<uint8_t>({0x01}));
  assert(uart.tx[1] == std::vector<uint8_t>({0xF4,0x23,0x06,0x01,21}));
  uart.feed({0x00,0x05}); link.loop(); assert(r.successes == 1 && uart.available() == 1);
  assert(link.read(0x2306, 1, &r)); link.loop(); link.loop();
  uart.feed({21}); link.loop(); assert(r.successes == 2 && r.bytes[0] == 21);
  assert(link.write(0x2306, 1, &value, &r)); link.loop();
  uart.feed({0x01}); link.loop(); assert(r.errors == 1 && r.code == NACK);
  // Deadlines are absolute even while the reset state keeps transmitting.
  assert(link.read(0x0810, 2, &r));
  for (unsigned i = 0; i < 6; ++i) { fake_millis += 1000; link.loop(); }
  assert(r.errors == 2 && r.code == TIMEOUT);
  // Communication resumes after the failed request is discarded.
  assert(link.read(0x0810, 2, &r)); uart.feed({0x05}); link.loop(); link.loop();
  uart.feed({0x20,0x01}); link.loop(); assert(r.successes == 3 && r.bytes.size() == 2);
  assert(!link.read(0x0810, 0, &r)); assert(!link.write(0x0810, 10, &value, &r));
}
std::vector<uint8_t> frame(std::initializer_list<uint8_t> bytes) {
  std::vector<uint8_t> result(bytes); uint8_t checksum = 0;
  for (size_t i = 1; i < result.size(); ++i) checksum += result[i];
  result.push_back(checksum); return result;
}
void test_p300() {
  UARTDevice uart; OptolinkP300 link(&uart); Result r;
  fake_millis = 100; link.onData(received); link.onError(failed); link.begin();
  uint8_t value = 21; assert(link.write(0x2306, 1, &value, &r));
  link.loop(); uart.feed({0x05}); link.loop(); link.loop(); uart.feed({0x06}); link.loop();
  link.loop(); link.loop(); assert(uart.tx.back() == frame({0x41,0x06,0x00,0x02,0x23,0x06,0x01,21}));
  uart.feed({0x06}); link.loop();
  auto reply = frame({0x41,0x05,0x01,0x02,0x23,0x06,0x01});
  uart.rx.insert(uart.rx.end(),reply.begin(),reply.end()); link.loop();
  assert(r.successes == 1 && r.bytes[0] == 21); link.loop();
  assert(link.read(0x2306,1,&r)); link.loop(); link.loop(); uart.feed({0x06}); link.loop();
  reply = frame({0x41,0x06,0x01,0x01,0x23,0x06,0x01,21});
  uart.rx.insert(uart.rx.end(),reply.begin(),reply.end()); link.loop(); assert(r.successes == 2);
  link.loop(); assert(link.read(0x2306,1,&r)); link.loop(); link.loop(); uart.feed({0x06}); link.loop();
  uart.feed({0x41,0xff}); link.loop(); assert(r.errors == 1 && r.code == LENGTH);
}
void test_entities_and_hub() {
  OPTOLINKNumber number;
  number.setAddress(0x2306); number.setLength(1);
  OPTOLINKSwitch sw;
  sw.setAddress(0x2302); sw.setLength(1); sw.inverted = true;
  uint8_t bytes[1] = {19};
  number.decode(bytes, 1);
  assert(number.state == 19 && number.publications == 1);
  number.control(21.3f);
  assert(number.state == 19 && number.publications == 1);
  number.encode(bytes, 1); assert(bytes[0] == 21);
  number.control(NAN); number.encode(bytes, 1); assert(bytes[0] == 21);
  sw.write_state(true); sw.encode(bytes, 1);
  assert(bytes[0] == 1 && sw.publications == 0);
  sw.decode(bytes, 1); assert(sw.state == false && sw.publications == 1);

  // Exercise the real hub and entity with a simulated KW boiler.
  // The original ESPHome component is lifetime-managed; the test uses it for the process lifetime.
  static VitoConnect hub;
  hub.set_protocol("KW"); hub.register_datapoint(&number); hub.setup();
  fake_millis = 100;
  hub.loop();  // Queue desired value; no polling backlog can precede it.
  hub.feed({0x05}); hub.loop(); hub.loop();
  assert(hub.tx.back() == std::vector<uint8_t>({0xF4,0x23,0x06,0x01,21}));
  hub.feed({0x00}); hub.loop(); assert(number.state == 19);
  hub.loop(); assert(hub.tx.back() == std::vector<uint8_t>({0xF7,0x23,0x06,0x01}));
  hub.feed({21}); hub.loop(); assert(number.state == 21 && number.getLastUpdate() == 0);
}
int main() {
  test_callback_overloads(); test_queue(); test_scheduler(); test_failure_and_fairness(); test_kw(); test_p300(); test_entities_and_hub();
  std::cout << "All Optolink regression tests passed\n";
}
