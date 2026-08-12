#ifndef AGENT_WORKFLOW_RUNTIME_AGENT_EVENTS_H
#define AGENT_WORKFLOW_RUNTIME_AGENT_EVENTS_H

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/event.h"  // graphflow::core::EventT
#include "agent_engine/core/types.h"  // agent_engine::SystemPromptBlock, Message, ToolCall, TokenUsage, MessageRole
#include "agent_engine/protocol/chat_completion_codec.h"  // ChatCompletionResponse
#include "agent_engine/protocol/result.h"                // Result, AgentError
#include "agent_engine/runtime/workflow_api_types.h"     // UserAnswer

namespace agent_engine {

// ============================================================================
// AgentId
// ============================================================================
//
// A stable identifier for an agent managed by the workflow manager. It is a
// plain string alias so AgentEngineEvent can carry it without pulling in the id
// generator (Task 9). The generator lives in agent_id_generator.h and shares
// this alias.
using AgentId = std::string;
using RequestId = std::uint64_t;

// ============================================================================
// Event taxonomy overview
// ============================================================================
//
// The workflow event families in this file:
//
//   1. The main-flow advance event `FlowToken` — the single concrete edge
//      event type that advances a turn from one node to the next. Each
//      main-flow edge publishes a FlowToken carrying the originating
//      generation so downstream nodes can correlate it with their turn.
//      Branch intent (final/error/snapshot/progress) is expressed by the
//      edge `condition` label, not by separate branch event types; branch
//      payloads ride the turn flow context (finalContent/terminalError).
//
//   2. Control / ingress payloads — SubmitRequested, ResumeRequested,
//      CancelRequested, and WorkflowPublicEvent. These derive from
//      graphflow::core::EventT and are the typed messages the facade publishes
//      on the main bus (on the AgentWorkflowTopics constants below) to drive
//      a turn from outside.
//
//   3. Public workflow events — the AgentEvent variant delivered to
//      external subscribers (via AgentWorkflow::subscribe). They carry the
//      user-facing outcomes (started, question asked, completed, failed) and
//      mid-turn progress. They remain plain structs and ride INSIDE a
//      WorkflowPublicEvent wrapper when crossing the main bus.
//
// UsageUpdated is an internal-only bookkeeping struct (not a routed edge).
//
// The manager wrapper (AgentEngineEvent) is the ONLY place an AgentId is
// attached. It wraps a AgentEvent together with the owning agent's id so
// manager-level subscribers can route outcomes back to the originating agent.

// ============================================================================
// AgentWorkflowTopics
// ============================================================================
//
// Stable string constants for the EventBus topics the agent workflow runtime
// publishes/subscribes on the main bus. The ingress topics carry control
// payloads (SubmitRequested / ResumeRequested / CancelRequested); the
// workflow.* topics carry WorkflowPublicEvent wrappers around the public
// AgentEvent alternatives.
struct AgentWorkflowTopics {
    static constexpr std::string_view Submit = "agent.submit";
    static constexpr std::string_view Resume = "agent.resume";
    static constexpr std::string_view Cancel = "agent.cancel";
    static constexpr std::string_view RequestStarted = "workflow.request_started";
    static constexpr std::string_view UserQuestion = "workflow.user_question";
    static constexpr std::string_view ToolPermission = "workflow.tool_permission";
    static constexpr std::string_view RequestCompleted = "workflow.request_completed";
    static constexpr std::string_view RequestFailed = "workflow.request_failed";
    static constexpr std::string_view Progress = "workflow.progress";
    static constexpr std::string_view ToolCallStarted = "workflow.tool_call_started";
    static constexpr std::string_view ToolCallCompleted = "workflow.tool_call_completed";
    static constexpr std::string_view CancellationRequested =
        "workflow.cancellation_requested";
    static constexpr std::string_view RequestCancelled = "workflow.request_cancelled";
};

// ============================================================================
// PreparedPrompt / FlowPayload
// ============================================================================
//
// Turn-scoped prompt + the payload bag that rides the FlowToken edge event.
//
// `PreparedPrompt` mirrors the two forms the prompt can take: a flat
// `systemPrompt` string OR a vector of cache-controlled `blocks` (when
// `useBlocks` is true the downstream provider consumes `blocks` to honor
// per-block cache_control).
//
// `FlowPayload` carries the 5 turn-scoped data slots that used to live in the
// shared `AgentFlowContext` on the turn context. Each slot is single-writer /
// single-reader along one edge; the producer `make_shared`s a FlowPayload,
// fills the one slot it owns, and moves it into the FlowToken. The consumer
// moves the slot out. `publishEdge` copies the FlowToken (shallow — the
// shared_ptr bumps the refcount) per matching output edge, so every edge that
// receives the token shares the same FlowPayload object; within one edge the
// synchronous EventBus dispatch hands all subscribers the same `FlowToken&`.
// Consume-once is preserved by edge-event lifetime: once the FlowToken goes
// out of scope after dispatch, no later handler can reach the payload (the
// inline `.reset()` clears of the old turn-context design are no longer
// needed). If a future topology wires multiple subscribers on one edge, they
// would share the payload by reference — guard accordingly then.
struct PreparedPrompt {
    std::string systemPrompt;                                  // plain-text form
    std::vector<agent_engine::SystemPromptBlock> blocks;  // block form (prompt caching on)
    bool useBlocks = false;  // true => use `blocks`; false => use `systemPrompt`
};

struct FlowPayload {
    std::optional<PreparedPrompt> prompt;
    std::optional<ChatCompletionResponse> completion;
    // True when ClawLLMNode already forwarded completion content through a
    // streaming/non-streaming progress event. AssistantDispatchNode uses this
    // to publish missing mixed content without duplicating streamed text.
    bool completionContentProgressEmitted = false;
    // The complete, model-ordered tool-call list (absent when the completion
    // carried no tool calls). Consumed exactly once by ToolHandlingNode.
    std::optional<std::vector<ToolCall>> toolCalls;
    // Branch payloads (FlowToken + condition routing):
    //   - finalContent: final assistant content (condition="final" branch).
    //   - terminalError: terminal failure (condition="error" branch).
    std::optional<std::string> finalContent;
    std::optional<AgentError> terminalError;
};

// ============================================================================
// Main-flow advance event
// ============================================================================
//
// The authoritative main-flow event is `FlowToken`: a single concrete edge
// event type that advances a turn from one node to the next. Each main-flow
// edge publishes a FlowToken carrying the originating generation so downstream
// nodes can correlate it with their turn. Branch intent (final/error/
// snapshot/progress) is expressed by the edge `condition` label; branch
// payloads ride the FlowToken itself (finalContent/terminalError in the
// `payload` shared_ptr), not the turn flow context.
//
// `payload` is null for payload-less advances (the main-flow signal, the
// snapshot/progress side edges, and the error edge when a caller uses
// publishFailure — which always fills terminalError). It is non-null when a
// node is handing a data slot to the downstream consumer (prompt/completion/
// toolCalls/finalContent/terminalError).
//
// Per optional-output semantics, publishing FlowToken to zero matching
// consumers is silently a no-op — a missing edge is not a failure.

// Main-flow advance marker. Published by each node on its output edge to
// signal the turn is ready to proceed to the next node. `payload` carries the
// turn-scoped data slot when the edge is data-bearing; null otherwise.
struct FlowToken : graphflow::core::EventT<FlowToken> {
    std::uint64_t generation = 0;
    std::shared_ptr<FlowPayload> payload;  // null for payload-less advances
    FlowToken() = default;
    explicit FlowToken(std::uint64_t gen) : generation(gen) {}
    FlowToken(std::uint64_t gen, std::shared_ptr<FlowPayload> p)
        : generation(gen), payload(std::move(p)) {}
};

// ============================================================================
// Ingress payload
// ============================================================================

// Input to UserInputNode: the raw user request text.
struct UserRequest {
    std::string text;
    // Optional per-query system prompt. Empty keeps the agent config prompt.
    std::string systemPrompt;
    // Skills whose full instructions must be loaded before this query runs.
    std::vector<std::string> preloadSkills;
};

// Posted by UserInputNode to kick off assembly + submission of a turn.
// Ingress payload: the facade publishes it on AgentWorkflowTopics::Submit.
struct SubmitRequested : graphflow::core::EventT<SubmitRequested> {
    UserRequest request;
    std::uint64_t generation = 0;

    SubmitRequested() = default;
    SubmitRequested(UserRequest req, std::uint64_t gen = 0)
        : request(std::move(req)), generation(gen) {}
};

// Emitted by AssistantDispatchNode when token usage is updated for the turn.
// Not a routed contract edge (see node_contracts.h); stays a plain aggregate.
struct UsageUpdated {
    TokenUsage usage;
};

// ============================================================================
// Control / ingress payloads
// ============================================================================
//
// Typed messages the facade publishes on the main EventBus to drive a turn
// from outside (resume after a user question, cancel a running turn, and the
// public AgentEvent wrapper). Each derives from graphflow::core::EventT.

// Resume a paused turn (status == WaitingForUser) with the user's answer.
// Published on AgentWorkflowTopics::Resume.
struct ResumeRequested : graphflow::core::EventT<ResumeRequested> {
    UserAnswer answer;
    std::uint64_t generation = 0;

    ResumeRequested() = default;
    ResumeRequested(UserAnswer value, std::uint64_t turn)
        : answer(std::move(value)), generation(turn) {}
};

// Cancel a running / paused turn. Published on AgentWorkflowTopics::Cancel.
struct CancelRequested : graphflow::core::EventT<CancelRequested> {
    std::uint64_t generation = 0;

    CancelRequested() = default;
    explicit CancelRequested(std::uint64_t turn) : generation(turn) {}
};

// ============================================================================
// Public workflow events
// ============================================================================
//
// The user-facing outcomes delivered to subscribers via AgentEvent. The
// variant holds exactly these alternatives: RequestStarted,
// UserQuestionAsked, RequestCompleted, RequestFailed, and RequestProgress.
// These remain plain aggregate structs; they ride inside a WorkflowPublicEvent
// when crossing the main bus.

// Emitted when a request starts being processed.
struct RequestStarted {
    RequestId requestId = 0;
    std::string text;
};

// Emitted when the agent asks the user a question mid-turn (ask_user pause).
// The structured fields (header/question/options) are decoded once at the
// publishing node (ToolHandlingNode) from the ask_user tool_input JSON, so
// subscribers (e.g. the CLI) need not parse tool_input themselves.
struct UserQuestionOption {
    std::string label;
    std::string value;
    std::string description;
};
struct UserQuestionAsked {
    RequestId requestId = 0;
    ToolCall toolCall;                       // 原始调用（correlation）
    std::string header = "Question";
    std::string question;
    std::vector<UserQuestionOption> options;
};

// Emitted when a non-safe tool call is waiting for an explicit allow/deny
// decision. This is deliberately separate from UserQuestionAsked so clients
// never have to infer a permission prompt from an empty question payload.
struct ToolPermissionRequested {
    RequestId requestId = 0;
    ToolCall toolCall;
    PermissionLevel level = PermissionLevel::SAFE;
    std::string reason;
};

// Emitted on final success: the response content and accumulated token usage.
struct RequestCompleted {
    RequestId requestId = 0;
    std::string content;
    TokenUsage usage;
};

// Emitted on final failure.
struct RequestFailed {
    RequestId requestId = 0;
    AgentError error;
};

// Categorical kind of a mid-turn progress notice. Mirrors the claw/SDK
// progress message families so a subscriber can route progress by kind
// (thinking chunks, content deltas, tool progress, skill loads, etc.).
enum class ProgressCategory {
    Thinking,
    Content,
    Tool,
    Compact,
    Skill,
    Persistence,
    Warning
};

// Public progress event (thinking chunks, content deltas, tool progress, etc.).
// Emitted by the LLM node during streaming and by other nodes that surface
// non-terminal progress. `toolCallId` is set when the progress is about a
// specific tool call; `queryId`/`sessionId` carry optional correlation.
struct RequestProgress {
    RequestId requestId = 0;
    ProgressCategory category = ProgressCategory::Content;
    std::string text;
    std::string toolCallId;     // optional, when the progress is about a specific tool call
    std::string queryId;        // optional correlation (from turn.queryId)
    std::string sessionId;       // optional correlation
};

struct AgentCreated {
    std::optional<AgentId> parentAgentId;
};

enum class AgentDestroyReason { Explicit, EngineStopped, ParentCompleted };

struct AgentDestroyed {
    AgentDestroyReason reason = AgentDestroyReason::Explicit;
};

struct ToolCallStarted {
    RequestId requestId = 0;
    ToolCall toolCall;
};

enum class ToolCallStatus { Succeeded, Failed, Cancelled };

struct ToolCallCompleted {
    RequestId requestId = 0;
    ToolCall toolCall;
    ToolCallStatus status = ToolCallStatus::Succeeded;
    nlohmann::json result;
    std::optional<AgentError> error;
};

struct CancellationRequested {
    RequestId requestId = 0;
};

struct RequestCancelled {
    RequestId requestId = 0;
    ErrorCode reason = ErrorCode::Cancelled;
};

using AgentEvent =
    std::variant<AgentCreated, AgentDestroyed, RequestStarted, RequestProgress,
                 UserQuestionAsked, ToolPermissionRequested, ToolCallStarted, ToolCallCompleted,
                 CancellationRequested, RequestCancelled, RequestCompleted,
                 RequestFailed>;

// Wrapper carrying one of the public AgentEvent alternatives across the
// main bus. Published on the workflow.* AgentWorkflowTopics. Defined here
// (after the AgentEvent alias) because it embeds a AgentEvent member.
struct WorkflowPublicEvent : graphflow::core::EventT<WorkflowPublicEvent> {
    AgentEvent event;

    WorkflowPublicEvent() = default;
    explicit WorkflowPublicEvent(AgentEvent value) : event(std::move(value)) {}
};

// ============================================================================
// AgentEngineEvent
// ============================================================================
//
// Wrapper that attaches an AgentId to a public AgentEvent. This is the ONLY
// type that crosses the per-agent id boundary: manager-level subscribers
// (Task 9) receive AgentEngineEvent so they know which agent produced the outcome.
// Per-agent AgentEvent subscribers (Task 8) receive the bare AgentEvent
// with no id.
struct AgentEngineEvent {
    AgentId agentId;
    AgentEvent event;
};

// ============================================================================
// Subscription handle types
// ============================================================================
//
// Opaque handles returned by subscribe()/subscribeManager() (implemented in
// Tasks 8/9). The actual subscriber storage lives in AgentWorkflow / Manager;
// these structs only carry the unsubscribe callable so callers can detach
// without needing to know the storage details.

// Handler invoked for each public AgentEvent delivered to a subscriber.
using AgentEventHandler = std::function<void(const AgentEvent&)>;

// RAII-ish handle for a workflow-event subscription. Call unsubscribe() to
// detach; the handle does not own lifetime beyond that call.
struct WorkflowSubscription {
    std::function<void()> unsubscribe;
};

// Handler invoked for each AgentEngineEvent delivered to a manager-level subscriber.
using AgentEngineEventHandler = std::function<void(const AgentEngineEvent&)>;

// Handle for a manager-event subscription.
struct AgentEngineSubscription {
    std::function<void()> unsubscribe;
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_RUNTIME_AGENT_EVENTS_H
