#ifndef AGENT_WORKFLOW_RUNTIME_AGENT_TURN_CONTEXT_H
#define AGENT_WORKFLOW_RUNTIME_AGENT_TURN_CONTEXT_H

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent_engine/protocol/chat_completion_codec.h"  // ChatCompletionResponse
#include "agent_engine/protocol/result.h"  // Result<json> for pendingToolBatchDenied, AgentError
#include "agent_engine/core/types.h"  // agent_engine::SystemPromptBlock, Message, ToolCall, TokenUsage, MessageRole

namespace agent_engine {

// ============================================================================
// PendingQuestion
// ============================================================================
//
// A question the agent poses to the user mid-turn (e.g. via a
// `wait_response`-style tool call). Stored on the turn context so a later
// user response can resume the turn. Kept intentionally minimal: the agent
// workflow serializes the question text and optional choices to the user and
// stores the user's textual answer in `answer` once received.
struct PendingQuestion {
    std::string question;                  // The question text to present to the user.
    std::vector<std::string> options;      // Optional fixed choices (may be empty).
    std::string answer;                    // Filled in when the user responds.
    bool answered = false;                 // True once `answer` has been set.
    std::string toolCallId;                // The ask_user tool_call_id this question answers.
    nlohmann::json selectedValues;          // Selected option values from the user's answer.
    nlohmann::json rawArguments;           // The full ask_user arguments for re-validation/surfacing.
};

// ============================================================================
// PendingInteractionKind / PendingInteraction
// ============================================================================
//
// Generalized mid-turn interaction the agent is waiting on. `AskUser` covers
// the legacy PendingQuestion flow (a user-facing question with optional
// choices); `ToolPermission` covers a tool call that needs explicit user
// approval before execution. `None` means the turn is not blocked on a user
// interaction.
enum class PendingInteractionKind {
    None,
    AskUser,
    ToolPermission
};

// A pending mid-turn interaction. When `kind` is `AskUser`, the legacy
// `PendingQuestion` on the turn context carries the question text/options;
// `toolCallId`/`toolName`/`arguments` here mirror the originating tool call
// for the permission case. For `ToolPermission`, the tool call is held off
// until the user grants it.
struct PendingInteraction {
    PendingInteractionKind kind = PendingInteractionKind::None;
    std::string toolCallId;
    std::string toolName;
    nlohmann::json arguments;
};

// A denied tool-call result: (tool_call_id, denial Result). Used by the
// permission batch pause state below.
using ToolBatchDenial = std::pair<std::string, Result<nlohmann::json>>;

// ============================================================================
// PendingToolPauseKind / PendingToolHandling
// ============================================================================
//
// The unified tool-handling pause/resume state for the AgentToolHandlingNode.
// `PendingToolHandling` tracks the ordered tool calls for the current turn, the
// per-call results accumulated so far (one optional Result per original call, in
// order; empty when not yet produced), the cursor into that list, and — when
// the turn is paused awaiting the user — the kind of pause (ask_user question
// or tool-permission approval) plus the tool_call_id at which it paused. This
// supersedes the legacy batch pause fields above for the authoritative unified
// graph; the legacy fields remain for source compatibility.
enum class PendingToolPauseKind { None, AskUser, ToolPermission };

struct PendingToolHandling {
    bool active = false;
    std::vector<ToolCall> toolCalls;
    std::vector<std::optional<Result<nlohmann::json>>> results;
    std::size_t cursor = 0;
    PendingToolPauseKind pauseKind = PendingToolPauseKind::None;
    std::string pausedToolCallId;

    bool isPaused() const noexcept {
        return pauseKind != PendingToolPauseKind::None;
    }
    void reset() {
        active = false;
        toolCalls.clear();
        results.clear();
        cursor = 0;
        pauseKind = PendingToolPauseKind::None;
        pausedToolCallId.clear();
    }
};

// ============================================================================
// PreparedPrompt / FlowPayload
// ============================================================================
//
// `PreparedPrompt` and `FlowPayload` (the turn-scoped data bag) now live in
// agent_events.h and ride the FlowToken edge event itself, not the turn
// context. They are forward-visible here only because `agent_events.h` is
// included below; the turn context no longer holds a `flow` member.

// ============================================================================
// AgentTurnContext
// ============================================================================
//
// Per-turn mutable state. A turn is one begin/commit (or begin/rollback)
// cycle during which the agent reasons, calls tools, and optionally asks the
// user a question. The session state owns exactly one turn context; it is
// reset at the start of each turn.
//
// Fields:
//   - messageSnapshotPos: index into AgentSessionState::messages captured at
//     beginTurn(); rollbackTurn() truncates messages back to this position.
//   - toolRoundCount: number of tool-call rounds executed this turn; capped
//     by AgentConfig::maxToolRounds.
//   - currentUsage: token usage accumulated for the current turn (summed
//     across LLM calls).
//   - pendingQuestion: set when the agent asks the user a question mid-turn;
//     cleared when the user responds or the turn ends.
//   - toolResults: tool-call-id -> result content, used to deduplicate tool
//     executions within a turn (Task 7 reads this to avoid re-running a tool
//     whose result is already available).
//
// Expanded per-turn query metadata (Task 3): query/chain identification,
// depth, deadline, discovered skills, turn counter, and a generalized
// pending-interaction descriptor. All are cleared by reset().
struct AgentTurnContext {
    std::size_t messageSnapshotPos = 0;     // Saved messages.size() at beginTurn().
    int toolRoundCount = 0;                 // Tool-call rounds executed this turn.
    TokenUsage currentUsage;               // Token usage for the current turn.
    PendingQuestion pendingQuestion;       // Mid-turn user question, if any.

    // tool-call-id -> serialized tool result content. Keyed by the assistant
    // tool call id so the same call is not executed twice in one turn.
    std::unordered_map<std::string, std::string> toolResults;

    // ---- Expanded per-turn query metadata (Task 3) ----------------------
    std::string queryId;                   // Unique id of the originating user query.
    std::string chainId;                   // Subagent chain id this turn belongs to.
    int depth = 0;                         // Subagent depth (0 = top-level agent).
    std::string parentToolCallId;          // Tool-call-id of the parent Agent call, if any.
    std::chrono::steady_clock::time_point deadline;  // Turn deadline; default-constructed == none.
    std::unordered_set<std::string> discoveredSkills;  // Skills discovered this turn.
    std::vector<std::string> preloadedSkills;          // Skills requested for this query.
    std::vector<std::string> loadedSkills;             // Successfully injected skills.
    std::string systemPromptOverride;                  // Per-query system prompt.
    int turnCount = 0;                     // Monotonic turn counter within the query.
    PendingInteraction pendingInteraction;  // Generalized mid-turn interaction.

    // ---- Permission batch pause state (Task 8) ---------------------------
    // When ToolPermissionNode hits a PROMPT_USER call mid-batch, it pauses the
    // turn and stores the REMAINING (not-yet-evaluated) calls plus the
    // accumulated allow/deny decisions from the prefix already evaluated, so
    // the UserAnswerNode resume path can resume evaluation without losing
    // prior results. `pendingToolBatchIndex` records the original-batch index
    // at which the pause occurred (for diagnostics). `pendingToolBatchFull` is
    // the ORIGINAL full batch (for result ordering at the merge stage). All
    // cleared by reset().
    std::vector<ToolCall> pendingToolBatch;        // remaining calls to evaluate.
    std::vector<ToolCall> pendingToolBatchAllowed; // allowed calls accumulated so far.
    std::vector<ToolBatchDenial> pendingToolBatchDenied;  // denied (id -> Result) accumulated so far.
    std::vector<ToolCall> pendingToolBatchFull;    // original full batch (order reference).
    std::size_t pendingToolBatchIndex = 0;

    // ---- Unified tool-handling pause/resume state (Task 1) ----------------
    // Authoritative state for the AgentToolHandlingNode: tracks the ordered
    // tool calls for the turn, accumulated per-call results, a cursor, and the
    // pause kind / paused tool_call_id when blocked on the user. Cleared by
    // reset(); consulted by isWaitingForUser().
    PendingToolHandling pendingToolHandling;

    // Reset the turn context to a fresh state. `snapshotPos` is the new
    // message snapshot position (typically messages.size() at beginTurn()).
    void reset(std::size_t snapshotPos) {
        messageSnapshotPos = snapshotPos;
        toolRoundCount = 0;
        currentUsage = TokenUsage{};
        pendingQuestion = PendingQuestion{};
        toolResults.clear();
        // Clear all expanded metadata too.
        queryId.clear();
        chainId.clear();
        depth = 0;
        parentToolCallId.clear();
        deadline = std::chrono::steady_clock::time_point{};
        discoveredSkills.clear();
        preloadedSkills.clear();
        loadedSkills.clear();
        systemPromptOverride.clear();
        turnCount = 0;
        pendingInteraction = PendingInteraction{};
        // Clear permission batch pause state.
        pendingToolBatch.clear();
        pendingToolBatchAllowed.clear();
        pendingToolBatchDenied.clear();
        pendingToolBatchFull.clear();
        pendingToolBatchIndex = 0;
        // Clear unified tool-handling pause/resume state.
        pendingToolHandling.reset();
        // Turn-scoped prompt/completion/tool-calls/final/terminalError no
        // longer live here — they ride the FlowToken edge event as a
        // shared_ptr<FlowPayload> (see agent_events.h) and are released when
        // the edge event goes out of scope. Nothing to reset on the turn.
    }

    // True when the agent has an outstanding, unanswered user interaction.
    // This covers BOTH the new generalized PendingInteraction (AskUser or
    // ToolPermission) AND the legacy PendingQuestion flow, so existing nodes
    // that only set pendingQuestion keep working unchanged. It ALSO returns
    // true when the unified tool-handling state machine is paused on the user
    // (ask_user or tool-permission approval).
    bool isWaitingForUser() const noexcept {
        return pendingInteraction.kind != PendingInteractionKind::None ||
               (!pendingQuestion.question.empty() && !pendingQuestion.answered) ||
               pendingToolHandling.isPaused();
    }
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_RUNTIME_AGENT_TURN_CONTEXT_H
