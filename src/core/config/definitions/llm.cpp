// [LLM] settings, scope game.
// API keys are never settings: the two *_api_key values are the names of keys in user/secrets/
// (the secret store), edited by the LLM tab view, hidden from the generic table.
#include "core/config/catalog.hpp"

namespace ulana {

namespace {
SettingDefinition llm(std::string id, SettingType type, std::string name, std::string description, SettingValue def) {
  SettingDefinition d;
  d.id = std::move(id);
  d.section = "LLM";
  d.tab = Tab::LLM;
  d.scope = Scope::Game;
  d.type = type;
  d.name = std::move(name);
  d.description = std::move(description);
  d.default_value = std::move(def);
  return d;
}
SettingDefinition grouped(std::string group, SettingDefinition d) {
  d.group = std::move(group);
  return d;
}
SettingDefinition num(std::string id, SettingType type, std::string name, std::string description, SettingValue def,
                      double min, double max, bool advanced = false) {
  SettingDefinition d = llm(std::move(id), type, std::move(name), std::move(description), std::move(def));
  d.min = min;
  d.max = max;
  d.advanced = advanced;
  return d;
}
}  // namespace

void register_llm_settings(Catalog& c) {
  c.set_section_description("LLM", "The language model the characters think with: a local server or a cloud service.");

  c.add(grouped("Conversation LLM", llm("llm_url", SettingType::String, "Server URL",
            "Address of an OpenAI-compatible server, ending in /v1. Local servers: KoboldCpp "
            "http://127.0.0.1:5001/v1, LM Studio http://127.0.0.1:1234/v1, Ollama http://127.0.0.1:11434/v1, "
            "llama.cpp http://127.0.0.1:8080/v1, text-generation-webui http://127.0.0.1:5000/v1. Cloud: "
            "https://openrouter.ai/api/v1, https://api.openai.com/v1.",
            std::string("http://127.0.0.1:5001/v1"))));
  c.add(grouped("Conversation LLM", llm("llm_model", SettingType::String, "Model",
            "Model name. Empty: the server's own model (local servers). \"List models\" fills the choices.",
            std::string(""))));
  auto key = llm("llm_api_key", SettingType::String, "API key",
                 "Name of the key in ULANA's secrets folder (the key itself is never stored in settings).", std::string(""));
  key.hidden = true;
  c.add(grouped("Conversation LLM", key));
  auto params = llm("llm_params", SettingType::String, "Request parameters",
                    "Extra JSON parameters sent with every request, e.g. {\"max_tokens\": 250, \"stop\": [\"#\"]}. "
                    "Group replies always get at least 250 max_tokens.",
                    std::string("{\"max_tokens\": 250, \"stop\": [\"#\"]}"));
  params.advanced = true;
  c.add(grouped("Conversation LLM", params));
  auto sort = llm("openrouter_provider_sort", SettingType::Selection, "OpenRouter provider choice",
                  "Which provider OpenRouter picks for a model: latency (fastest first word, default), throughput, "
                  "price, or none (OpenRouter decides). Only used with OpenRouter.",
                  std::string("latency"));
  sort.options = {"latency", "throughput", "price", "none"};
  c.add(grouped("Conversation LLM", sort));
  c.add(grouped("Conversation LLM", llm("llm_thinking_off", SettingType::Bool, "Turn thinking off",
            "For thinking models (Qwen3, Nemotron...): adds the \"Turn thinking off\" prompt part (by default "
            "\"detailed thinking off\" and \"/no_think\") to the end of every request, so the model answers at once "
            "instead of thinking first.",
            true)));
  c.add(grouped("Conversation LLM", num("llm_first_token_timeout_s", SettingType::Int, "Answer timeout (s)",
            "How long to wait for the first word of an answer before giving up.", std::int64_t{60}, 5, 600, true)));
  c.add(grouped("Conversation LLM", num("llm_retries", SettingType::Int, "Retries",
            "How many times a failed or empty answer is asked again before the character says it cannot answer.",
            std::int64_t{2}, 0, 5, true)));
  c.add(grouped("Conversation LLM", num("context_size", SettingType::Int, "Context size (tokens)",
            "Model context size, used when the server does not report it.", std::int64_t{8192}, 2048, 1048576, true)));
  c.add(grouped("Conversation LLM", num("token_chars_ratio", SettingType::Float, "Characters per token",
            "Token estimate when the server cannot count tokens: characters divided by this number.", 3.5, 1.0, 8.0,
            true)));
  c.add(grouped("Conversation LLM", num("wait_time_buffer", SettingType::Float, "Extra wait after each line (s)",
            "Added after each spoken line before the next one.", 0.0, 0.0, 5.0, true)));

  c.add(grouped("Summary LLM", llm("summary_llm_enabled", SettingType::Bool, "Separate model for summaries",
                                    "Use another server or model (another provider too) to summarize conversations "
                                    "into memories. Off: summaries use the conversation LLM.",
                                    false)));
  auto surl = llm("summary_llm_url", SettingType::String, "Summary server URL",
                  "OpenAI-compatible server for summaries (when the separate model is on).", std::string(""));
  surl.group = "Summary LLM";
  surl.shown_if = "summary_llm_enabled";
  c.add(surl);
  auto smodel = llm("summary_llm_model", SettingType::String, "Summary model", "Model for summaries.", std::string(""));
  smodel.group = "Summary LLM";
  smodel.shown_if = "summary_llm_enabled";
  c.add(smodel);
  auto skey = llm("summary_llm_api_key", SettingType::String, "Summary API key",
                  "Name of the key in ULANA's secrets folder for the summary server.", std::string(""));
  skey.hidden = true;
  skey.group = "Summary LLM";
  skey.shown_if = "summary_llm_enabled";
  c.add(skey);
  auto sparams = llm("summary_llm_params", SettingType::String, "Summary request parameters",
                     "Extra JSON parameters for summary requests.", std::string("{\"max_tokens\": 400}"));
  sparams.advanced = true;
  sparams.group = "Summary LLM";
  sparams.shown_if = "summary_llm_enabled";
  c.add(sparams);
}

}  // namespace ulana
