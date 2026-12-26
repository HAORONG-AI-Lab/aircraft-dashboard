#include "mqtt/MqttSubscriber.h"

#include "state/TopicCache.h"

#include <mosquitto.h>
#include <trantor/utils/Logger.h>

#include <chrono>
#include <mutex>
#include <string>
#include <string_view>

namespace api {

namespace {

std::once_flag g_mosquitto_init_flag;

int64_t now_epoch_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

}  // namespace

MqttSubscriber::MqttSubscriber(MqttConfig config, MqttMessageCallback on_message)
    : config_(std::move(config)), on_message_(std::move(on_message)) {
  std::call_once(g_mosquitto_init_flag, []() { mosquitto_lib_init(); });
}

MqttSubscriber::~MqttSubscriber() {
  stop();
  if (mosq_ != nullptr) {
    mosquitto_destroy(mosq_);
    mosq_ = nullptr;
  }
}

bool MqttSubscriber::start() {
  if (started_.exchange(true)) {
    return true;
  }

  mosq_ = mosquitto_new(config_.client_id.c_str(), true, this);
  if (mosq_ == nullptr) {
    LOG_ERROR << "Failed to allocate libmosquitto client";
    started_.store(false);
    return false;
  }

  mosquitto_connect_callback_set(mosq_, &MqttSubscriber::handle_connect);
  mosquitto_disconnect_callback_set(mosq_, &MqttSubscriber::handle_disconnect);
  mosquitto_message_callback_set(mosq_, &MqttSubscriber::handle_message);
  mosquitto_reconnect_delay_set(mosq_, 1, 15, true);

  const int conn_rc =
      mosquitto_connect(mosq_, config_.host.c_str(), config_.port, config_.keepalive_sec);
  if (conn_rc != MOSQ_ERR_SUCCESS) {
    LOG_WARN << "MQTT initial connect failed (" << config_.host << ":" << config_.port
             << "): " << mosquitto_strerror(conn_rc) << " — retrying asynchronously";
    mosquitto_connect_async(mosq_, config_.host.c_str(), config_.port, config_.keepalive_sec);
  }

  const int loop_rc = mosquitto_loop_start(mosq_);
  if (loop_rc != MOSQ_ERR_SUCCESS) {
    LOG_ERROR << "MQTT loop_start failed: " << mosquitto_strerror(loop_rc);
    mosquitto_destroy(mosq_);
    mosq_ = nullptr;
    started_.store(false);
    return false;
  }

  LOG_INFO << "MQTT subscriber started for " << config_.host << ":" << config_.port << " ("
           << config_.topic_filter << ")";
  return true;
}

void MqttSubscriber::stop() {
  if (!started_.exchange(false)) {
    return;
  }
  if (mosq_ != nullptr) {
    mosquitto_disconnect(mosq_);
    mosquitto_loop_stop(mosq_, true);
  }
  connected_.store(false);
}

void MqttSubscriber::handle_connect(struct mosquitto* mosq, void* userdata, int rc) {
  auto* self = static_cast<MqttSubscriber*>(userdata);
  if (self == nullptr) {
    return;
  }
  if (rc != 0) {
    self->connected_.store(false);
    LOG_WARN << "MQTT broker rejected connection: " << mosquitto_connack_string(rc);
    return;
  }
  self->connected_.store(true);
  const int sub_rc = mosquitto_subscribe(mosq, nullptr, self->config_.topic_filter.c_str(), 0);
  if (sub_rc != MOSQ_ERR_SUCCESS) {
    LOG_ERROR << "MQTT subscribe failed for " << self->config_.topic_filter << ": "
              << mosquitto_strerror(sub_rc);
    return;
  }
  LOG_INFO << "MQTT connected and subscribed to " << self->config_.topic_filter;
}

void MqttSubscriber::handle_disconnect(struct mosquitto* /*mosq*/, void* userdata, int rc) {
  auto* self = static_cast<MqttSubscriber*>(userdata);
  if (self == nullptr) {
    return;
  }
  self->connected_.store(false);
  if (rc != 0) {
    LOG_WARN << "MQTT disconnected unexpectedly (rc=" << rc << "), will auto-reconnect";
  }
}

void MqttSubscriber::handle_message(struct mosquitto* /*mosq*/,
                                    void* userdata,
                                    const struct mosquitto_message* msg) {
  auto* self = static_cast<MqttSubscriber*>(userdata);
  if (self == nullptr || msg == nullptr || msg->topic == nullptr) {
    return;
  }

  const std::string_view topic(msg->topic);
  const std::string_view payload(
      (msg->payload != nullptr && msg->payloadlen > 0) ? static_cast<const char*>(msg->payload)
                                                       : "",
      msg->payloadlen > 0 ? static_cast<size_t>(msg->payloadlen) : 0);

  const int64_t ts_ms = now_epoch_ms();
  if (!TopicCache::instance().set(topic, payload, ts_ms)) {
    return;
  }

  if (self->on_message_) {
    self->on_message_(std::string(topic), std::string(payload), ts_ms);
  }
}

}  // namespace api
