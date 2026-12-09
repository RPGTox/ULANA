#include "core/llm/llm_client.hpp"

namespace ulana::llm {

const char* role_name(Message::Role r) {
  switch (r) {
    case Message::Role::System: return "system";
    case Message::Role::User: return "user";
    case Message::Role::Assistant: return "assistant";
  }
  return "user";
}

const char* error_name(Error::Code c) {
  switch (c) {
    case Error::Code::Network: return "network";
    case Error::Code::Http: return "http";
    case Error::Code::Auth: return "auth";
    case Error::Code::Timeout: return "timeout";
    case Error::Code::Cancelled: return "cancelled";
    case Error::Code::Empty: return "empty";
    case Error::Code::BadResponse: return "bad_response";
    case Error::Code::OnlyThinking: return "only_thinking";
  }
  return "network";
}

}  // namespace ulana::llm
