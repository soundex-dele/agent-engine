#ifndef AGENT_ENGINE_AGENT_CONFIG_H
#define AGENT_ENGINE_AGENT_CONFIG_H

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "protocol/result.h"

namespace agent_engine {

// ============================================================================
// Nested runtime configuration blocks (claw-aligned).
// ============================================================================
//
// These grouped value types mirror the claw agent runtime's configuration
// shape. They are ADDITIVE to the legacy flat fields below: the legacy
// `openai`/`agent`/`workflow` blocks still parse identically, and the new
// `llm`/`tools`/`skills`/`history`/`persistence` blocks layer on top. An
// explicit `llm` block takes precedence over the legacy `openai` block.

struct LlmConfig {
    std::string provider = "openai";   // json "provider"
    std::string model;                 // json "model"
    std::string baseUrl;               // json "base_url"
    bool streaming = false;            // json "streaming"
    bool promptCaching = false;        // json "prompt_caching"
    std::string cacheTtl = "1h";        // json "cache_ttl"
};

struct ToolRuntimeConfig {
    bool permissions = true;           // json "permissions"
    int maxConcurrent = 10;             // json "max_concurrent"
    int timeoutMs = 120000;             // json "timeout_ms"
    int totalTimeoutMs = 300000;       // json "total_timeout_ms"
};

struct SkillConfig {
    bool enabled = true;               // json "enabled"
    bool dynamicLoading = true;        // json "dynamic_loading"
    std::string directory;            // json "directory"
    std::vector<std::string> preload;  // json "preload" (array of strings)
};

struct HistoryConfig {
    int maxRounds = 50;                // json "max_rounds"
    bool autoCompact = true;           // json "auto_compact"
    int compactTriggerRounds = 50;     // json "compact_trigger_rounds"
    int keepInitial = 4;               // json "keep_initial"
    int keepRecent = 20;               // json "keep_recent"
    bool frcEnabled = true;            // json "frc_enabled"
    int frcKeepRecent = 10;            // json "frc_keep_recent"
    int frcTriggerTurns = 5;          // json "frc_trigger_turns"
};

struct PersistenceConfig {
    bool enabled = false;              // json "enabled"
    std::string directory;             // json "directory"
    bool eagerFlush = false;           // json "eager_flush"
};

// ============================================================================
// AgentConfig
// ============================================================================
//
// Strongly-typed configuration for the agent workflow runtime. Produced by
// fromJson(), which validates the shape and returns a Result so callers can
// react to missing/invalid configuration without exceptions.
//
// Expected JSON shape (snake_case keys, matching the plan's reference):
//   {
//     "fake_provider": false,          // OPTIONAL: when true, the runtime uses
//                                      // an in-memory scripted transport (no
//                                      // network, no API key) for testing the
//                                      // workflow pipeline offline. When true,
//                                      // openai.model is NOT required.
//     "openai": {                      // LEGACY block (still supported)
//       "model": "gpt-4.1",            // REQUIRED (unless fake_provider=true)
//       "timeout_ms": 60000,
//       "max_retries": 2,
//       "max_completion_tokens": 4096
//     },
//     "agent": {                       // LEGACY block (extended)
//       "max_tool_rounds": 12,
//       "parallel_tool_calls": false,
//       "max_turns": 100,
//       "timeout_ms": 300000,
//       "max_agent_depth": 5
//     },
//     "llm": {                         // NEW: explicit LLM config (takes precedence)
//       "provider": "openai",
//       "model": "gpt-4.1",
//       "base_url": "",
//       "streaming": false,
//       "prompt_caching": false,
//       "cache_ttl": "1h"
//     },
//     "tools": { ... },                // NEW: ToolRuntimeConfig
//     "skills": { ... },               // NEW: SkillConfig
//     "history": { ... },              // NEW: HistoryConfig
//     "persistence": { ... },          // NEW: PersistenceConfig
//     "system_instruction": "You are a tool-using assistant.",
//     "custom_system_prompt": "",      // NEW: top-level
//     "append_system_prompt": "",      // NEW: top-level
//     "memory_mechanics_prompt": "",   // NEW: top-level
//     "workflow": {
//       "config_file": "/path/to/workflow.json"
//     }
//   }
//
// Defaults are applied for any optional key that is absent. The only hard
// failure at parse time is a missing `openai.model` (and no `llm.model`)
// when `fake_provider` is false (yields ErrorCode::InvalidConfiguration).
// Deeper cross-field validation is performed by validate().
//
// Parsing precedence (legacy -> new):
//   - Legacy `openai.model` populates `llm.model` when `llm` is absent.
//   - If `llm` is absent but `openai` is present, `llm.provider` defaults to
//     "openai".
//   - Explicit `llm` block values take precedence over legacy `openai` values.
//   - `fake_provider=true` relaxes the model requirement (and implies provider
//     "fake" unless an explicit `llm.provider` is given).
//
// API key handling: the config never stores or loads the API key. It must be
// provided at runtime via the OPENAI_API_KEY environment variable.
struct AgentConfig {
    // --- Provider selection ---
    // When true, ProductionAgentFactory registers a FakeLLMProvider
    // (in-memory, scripted responses) as the default LLM provider instead of
    // the real OpenAILlmProvider. Useful for testing the full workflow
    // pipeline without a network or key.
    bool fakeProvider = false;
    // --- OpenAI endpoint / request parameters (legacy, kept for compat) ---
    std::string model;                  // Model id (e.g. "gpt-4.1"). Required.
    int timeoutMs = 60000;             // Per-request HTTP timeout in ms.
    int maxRetries = 2;                // Max retry attempts on retryable errors.
    int maxCompletionTokens = 4096;    // max_tokens for the completion.

    // --- Agent loop parameters (legacy, kept for compat) ---
    int maxToolRounds = 300;            // Cap on tool-call rounds per turn.
    bool parallelToolCalls = false;    // Allow the model to issue parallel tool calls.

    // --- Prompt (legacy, kept for compat) ---
    std::string systemInstruction;     // Optional system instruction prepended to messages.

    // --- Workflow definition ---
    std::string workflowConfigFile;    // Path to the workflow pipeline JSON (may be empty).

    // --- Claw-aligned nested runtime blocks (new) ---
    LlmConfig llm;
    ToolRuntimeConfig tools;
    SkillConfig skills;
    HistoryConfig history;
    PersistenceConfig persistence;

    // --- Agent block extensions (new) ---
    int maxTurns = 100;            // json "max_turns"
    int maxAgentDepth = 5;         // json "max_agent_depth"
    // (maxToolRounds and parallelToolCalls above are shared with the agent block.)

    // --- Top-level prompt overrides (new) ---
    std::string customSystemPrompt;     // json "custom_system_prompt"
    std::string appendSystemPrompt;     // json "append_system_prompt"
    std::string memoryMechanicsPrompt;  // json "memory_mechanics_prompt"

    // ------------------------------------------------------------------------
    // Parse a JSON config object into an AgentConfig. Performs only
    // structural validation (object root, required model). Deeper cross-field
    // validation is deferred to validate().
    //
    // Returns failure with ErrorCode::InvalidConfiguration when the root is
    // not an object, the legacy `openai` block is missing on the real path,
    // or `openai.model`/`llm.model` are both absent when `fake_provider` is
    // false. Optional fields fall back to defaults.
    // ------------------------------------------------------------------------
    static Result<AgentConfig> fromJson(const nlohmann::json& j);

    // ------------------------------------------------------------------------
    // Cross-field validation. Returns success(true) when the config is sound,
    // or failure(ErrorCode::InvalidConfiguration) with a field-specific message.
    // Checks:
    //   - timeouts > 0 (llm/agent/tool timeouts)
    //   - history.compactTriggerRounds >= 1
    //   - history.frcKeepRecent >= 1
    //   - if persistence.enabled then persistence.directory non-empty
    //   - llm.provider in {"openai","anthropic","fake"} ("fake" implied when
    //     fake_provider is true)
    // ------------------------------------------------------------------------
    Result<bool> validate() const;
};

}  // namespace agent_engine
#endif  // AGENT_ENGINE_AGENT_CONFIG_H
