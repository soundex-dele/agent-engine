#include "agent_engine/agent_config.h"

#include <stdexcept>

namespace agent_engine {

// Helper: safely read an integer from a JSON object with a default.
static int readInt(const nlohmann::json& obj, const char* key, int fallback) {
    if (!obj.is_object()) return fallback;
    auto it = obj.find(key);
    if (it == obj.end() || !it->is_number_integer()) return fallback;
    return it->get<int>();
}

// Helper: safely read a boolean from a JSON object with a default.
static bool readBool(const nlohmann::json& obj, const char* key, bool fallback) {
    if (!obj.is_object()) return fallback;
    auto it = obj.find(key);
    if (it == obj.end() || !it->is_boolean()) return fallback;
    return it->get<bool>();
}

// Helper: safely read a string from a JSON object with a default.
static std::string readString(const nlohmann::json& obj, const char* key,
                              const std::string& fallback) {
    if (!obj.is_object()) return fallback;
    auto it = obj.find(key);
    if (it == obj.end() || !it->is_string()) return fallback;
    return it->get<std::string>();
}

// Helper: safely read a string array from a JSON object with a default.
static std::vector<std::string> readStringArray(const nlohmann::json& obj,
                                                const char* key,
                                                std::vector<std::string> fallback) {
    if (!obj.is_object()) return fallback;
    auto it = obj.find(key);
    if (it == obj.end() || !it->is_array()) return fallback;
    std::vector<std::string> out;
    out.reserve(it->size());
    for (const auto& el : *it) {
        if (el.is_string()) out.push_back(el.get<std::string>());
    }
    return out;
}

Result<AgentConfig> AgentConfig::fromJson(const nlohmann::json& j) {
    AgentConfig cfg;

    // The input must be an object. Treat anything else as invalid configuration
    // (this also covers the empty-object test case, which has no openai.model).
    if (!j.is_object()) {
        return Result<AgentConfig>::failure(
            AgentError(ErrorCode::InvalidConfiguration,
                      "Configuration root must be a JSON object."));
    }

    // --- fake_provider (optional, top-level) ---
    // When true, the factory builds an in-memory scripted transport and the
    // openai.model requirement is relaxed (a test flow has no real model).
    cfg.fakeProvider = readBool(j, "fake_provider", cfg.fakeProvider);

    // --- openai block (legacy; required: model, unless fake_provider is true) ---
    // The legacy openai block still drives the flat fields (model/timeoutMs/
    // maxRetries/maxCompletionTokens) for backward compatibility. It is also
    // the source for llm.model/llm.provider when no explicit `llm` block is
    // present.
    bool hasOpenai = false;
    const auto openai = j.find("openai");
    if (openai == j.end() || !openai->is_object()) {
        // The openai block is required for the real (non-fake) path. For the
        // fake path it is optional; if absent, leave model empty and skip the
        // model-presence check below.
        if (!cfg.fakeProvider) {
            return Result<AgentConfig>::failure(
                AgentError(ErrorCode::InvalidConfiguration,
                          "Missing required 'openai' configuration object."));
        }
    } else {
        hasOpenai = true;
        std::string model = readString(*openai, "model", "");
        if (model.empty() && !cfg.fakeProvider) {
            // The one hard failure (non-fake path): no model specified. The
            // fake path allows an empty/absent model.
            return Result<AgentConfig>::failure(
                AgentError(ErrorCode::InvalidConfiguration,
                          "Missing required 'openai.model'."));
        }
        cfg.model = std::move(model);
        cfg.timeoutMs = readInt(*openai, "timeout_ms", cfg.timeoutMs);
        cfg.maxRetries = readInt(*openai, "max_retries", cfg.maxRetries);
        cfg.maxCompletionTokens =
            readInt(*openai, "max_completion_tokens", cfg.maxCompletionTokens);
    }

    // --- llm block (new, explicit; takes precedence over legacy openai) ---
    bool llmProviderExplicit = false;  // did the llm block name a provider?
    const auto llm = j.find("llm");
    if (llm != j.end() && llm->is_object()) {
        // Explicit llm block: read every field, overriding legacy defaults.
        if (llm->contains("provider") && (*llm)["provider"].is_string()) {
            cfg.llm.provider = (*llm)["provider"].get<std::string>();
            llmProviderExplicit = true;
        }
        cfg.llm.model = readString(*llm, "model", cfg.llm.model);
        cfg.llm.baseUrl = readString(*llm, "base_url", cfg.llm.baseUrl);
        cfg.llm.streaming = readBool(*llm, "streaming", cfg.llm.streaming);
        cfg.llm.promptCaching = readBool(*llm, "prompt_caching", cfg.llm.promptCaching);
        cfg.llm.cacheTtl = readString(*llm, "cache_ttl", cfg.llm.cacheTtl);
    } else if (hasOpenai) {
        // No explicit llm block, but a legacy openai block is present: map the
        // legacy values into the new llm block. Provider defaults to "openai".
        cfg.llm.provider = "openai";
        cfg.llm.model = cfg.model;  // openai.model already parsed above
    }
    // fake_provider implies provider "fake" unless the llm block explicitly
    // named a different provider (the fake flag selects the scripted transport
    // at factory time, so the implied provider must be "fake" for consistency).
    if (cfg.fakeProvider && !llmProviderExplicit) {
        cfg.llm.provider = "fake";
    }

    // --- agent block (legacy + extended) ---
    const auto agent = j.find("agent");
    if (agent != j.end() && agent->is_object()) {
        cfg.maxToolRounds = readInt(*agent, "max_tool_rounds", cfg.maxToolRounds);
        cfg.parallelToolCalls =
            readBool(*agent, "parallel_tool_calls", cfg.parallelToolCalls);
        cfg.maxTurns = readInt(*agent, "max_turns", cfg.maxTurns);
        cfg.timeoutMs = readInt(*agent, "timeout_ms", cfg.timeoutMs);
        cfg.maxAgentDepth = readInt(*agent, "max_agent_depth", cfg.maxAgentDepth);
    }

    // --- tools block (new) ---
    const auto tools = j.find("tools");
    if (tools != j.end() && tools->is_object()) {
        cfg.tools.permissions = readBool(*tools, "permissions", cfg.tools.permissions);
        cfg.tools.maxConcurrent = readInt(*tools, "max_concurrent", cfg.tools.maxConcurrent);
        cfg.tools.timeoutMs = readInt(*tools, "timeout_ms", cfg.tools.timeoutMs);
        cfg.tools.totalTimeoutMs = readInt(*tools, "total_timeout_ms", cfg.tools.totalTimeoutMs);
    }

    // --- skills block (new) ---
    const auto skills = j.find("skills");
    if (skills != j.end() && skills->is_object()) {
        cfg.skills.enabled = readBool(*skills, "enabled", cfg.skills.enabled);
        cfg.skills.dynamicLoading =
            readBool(*skills, "dynamic_loading", cfg.skills.dynamicLoading);
        cfg.skills.directory = readString(*skills, "directory", cfg.skills.directory);
        cfg.skills.preload =
            readStringArray(*skills, "preload", cfg.skills.preload);
    }

    // --- history block (new) ---
    const auto history = j.find("history");
    if (history != j.end() && history->is_object()) {
        cfg.history.maxRounds = readInt(*history, "max_rounds", cfg.history.maxRounds);
        cfg.history.autoCompact =
            readBool(*history, "auto_compact", cfg.history.autoCompact);
        cfg.history.compactTriggerRounds =
            readInt(*history, "compact_trigger_rounds", cfg.history.compactTriggerRounds);
        cfg.history.keepInitial =
            readInt(*history, "keep_initial", cfg.history.keepInitial);
        cfg.history.keepRecent =
            readInt(*history, "keep_recent", cfg.history.keepRecent);
        cfg.history.frcEnabled =
            readBool(*history, "frc_enabled", cfg.history.frcEnabled);
        cfg.history.frcKeepRecent =
            readInt(*history, "frc_keep_recent", cfg.history.frcKeepRecent);
        cfg.history.frcTriggerTurns =
            readInt(*history, "frc_trigger_turns", cfg.history.frcTriggerTurns);
    }

    // --- persistence block (new) ---
    const auto persistence = j.find("persistence");
    if (persistence != j.end() && persistence->is_object()) {
        cfg.persistence.enabled =
            readBool(*persistence, "enabled", cfg.persistence.enabled);
        cfg.persistence.directory =
            readString(*persistence, "directory", cfg.persistence.directory);
        cfg.persistence.eagerFlush =
            readBool(*persistence, "eager_flush", cfg.persistence.eagerFlush);
    }

    // --- top-level prompt fields (legacy + new) ---
    cfg.systemInstruction = readString(j, "system_instruction", cfg.systemInstruction);
    cfg.customSystemPrompt =
        readString(j, "custom_system_prompt", cfg.customSystemPrompt);
    cfg.appendSystemPrompt =
        readString(j, "append_system_prompt", cfg.appendSystemPrompt);
    cfg.memoryMechanicsPrompt =
        readString(j, "memory_mechanics_prompt", cfg.memoryMechanicsPrompt);

    // --- workflow.config_file (optional) ---
    const auto workflow = j.find("workflow");
    if (workflow != j.end() && workflow->is_object()) {
        cfg.workflowConfigFile =
            readString(*workflow, "config_file", cfg.workflowConfigFile);
    }

    return Result<AgentConfig>::success(std::move(cfg));
}

Result<bool> AgentConfig::validate() const {
    // --- timeouts must be positive ---
    // llm/agent timeout (top-level timeoutMs is shared by both the legacy
    // openai request timeout and the agent block timeout_ms).
    if (timeoutMs <= 0) {
        return Result<bool>::failure(AgentError(
            ErrorCode::InvalidConfiguration,
            "timeout_ms must be > 0 (saw " + std::to_string(timeoutMs) + ")."));
    }
    if (tools.timeoutMs <= 0) {
        return Result<bool>::failure(AgentError(
            ErrorCode::InvalidConfiguration,
            "tools.timeout_ms must be > 0 (saw " +
                std::to_string(tools.timeoutMs) + ")."));
    }
    if (tools.totalTimeoutMs <= 0) {
        return Result<bool>::failure(AgentError(
            ErrorCode::InvalidConfiguration,
            "tools.total_timeout_ms must be > 0 (saw " +
                std::to_string(tools.totalTimeoutMs) + ")."));
    }

    // --- history retention sanity ---
    if (history.compactTriggerRounds < 1) {
        return Result<bool>::failure(AgentError(
            ErrorCode::InvalidConfiguration,
            "history.compact_trigger_rounds must be >= 1 (saw " +
                std::to_string(history.compactTriggerRounds) + ")."));
    }
    if (history.frcKeepRecent < 1) {
        return Result<bool>::failure(AgentError(
            ErrorCode::InvalidConfiguration,
            "history.frc_keep_recent must be >= 1 (saw " +
                std::to_string(history.frcKeepRecent) + ")."));
    }

    // --- persistence: when enabled, a directory is required ---
    if (persistence.enabled && persistence.directory.empty()) {
        return Result<bool>::failure(AgentError(
            ErrorCode::InvalidConfiguration,
            "persistence.directory must be non-empty when persistence is enabled."));
    }

    // --- llm.provider must be one of the supported providers ---
    // fake_provider implies "fake"; an explicit llm block may name any of the
    // three. Reject anything else.
    if (llm.provider != "openai" && llm.provider != "anthropic" &&
        llm.provider != "fake") {
        return Result<bool>::failure(AgentError(
            ErrorCode::InvalidConfiguration,
            "llm.provider must be one of {openai, anthropic, fake} (saw '" +
                llm.provider + "')."));
    }

    return Result<bool>::success(true);
}

}  // namespace agent_engine
