#pragma once

#include <drogon/WebSocketController.h>

#include <cstdint>
#include <string>

namespace api {

class WsController final : public drogon::WebSocketController<WsController> {
 public:
  void handleNewMessage(const drogon::WebSocketConnectionPtr& conn,
                        std::string&& message,
                        const drogon::WebSocketMessageType& type) override;

  void handleNewConnection(const drogon::HttpRequestPtr& req,
                           const drogon::WebSocketConnectionPtr& conn) override;

  void handleConnectionClosed(const drogon::WebSocketConnectionPtr& conn) override;

  static void broadcast(const std::string& topic,
                        const std::string& payload,
                        int64_t updated_at_ms);

  static size_t client_count();

  WS_PATH_LIST_BEGIN
  WS_PATH_ADD("/ws", drogon::Get);
  WS_PATH_LIST_END
};

}  // namespace api
