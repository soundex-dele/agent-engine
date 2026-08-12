#include "agent_engine/nodes/tool_handling_node.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent_engine/composition/agent_runtime_dependencies.h"  // AgentRuntimeDependencies (members)
#include "agent_engine/core/types.h"  // agent_engine::Message, MessageRole, ToolCall
#include "agent_engine/tools/tool_manager.h"  // agent_engine::ToolManager, Tool
#include "agent_engine/tools/tool_orchestrator.h"
#include "agent_engine/runtime/agent_events.h"
#include "agent_engine/runtime/agent_turn_context.h"
#include "agent_engine/protocol/result.h"

namespace agent_engine {

ToolHandlingNode::ToolHandlingNode(std::string name, graphflow::core::EventBus* bus,
                                   graphflow::core::Blackboard* blackboard,
                                   std::shared_ptr<AgentRuntimeContext> context,
                                   const nlohmann::json& /*params*/)
    : AgentWorkflowNode(std::move(name), bus, blackboard, std::move(context)) {}

bool ToolHandlingNode::subscribeInputs() {
    // Edge: subscribe to FlowToken on the per-edge bus. The upstream
    // AssistantDispatchNode packs the complete, model-ordered tool-call list
    // into the FlowToken's payload (payload->toolCalls) and advances the main
    // flow; this node pulls the tool calls from the token's payload instead of
    // the turn flow context.
    for (const auto& edge : getSubEdges()) {
        if (edge.dataType() == "FlowToken" && edge.condition().empty() &&
            edge.eventBus()) {
            edge.eventBus()->subscribeAll<FlowToken>(
                edge.name(),
                [this](FlowToken& token) { handleRequested(token); });
        }
    }
    // Ingress: ResumeRequested + CancelRequested on the MAIN bus.
    if (m_eventBus == nullptr) {
        return false;
    }
    m_eventBus->subscribeAll<ResumeRequested>(
        std::string(AgentWorkflowTopics::Resume),
        [this](ResumeRequested& event) { handleResume(event); });
    m_eventBus->subscribeAll<CancelRequested>(
        std::string(AgentWorkflowTopics::Cancel),
        [this](CancelRequested& event) { handleCancel(event); });
    return true;
}

void ToolHandlingNode::handleRequested(FlowToken& token) {
    // Reject stale generations.
    if (!gate().isCurrent(token.generation)) {
        return;
    }

    auto& pending = session().turn.pendingToolHandling;

    // Reject duplicate work: a turn already mid-processing tool calls is not
    // expecting a second FlowToken for the same generation.
    if (pending.active) {
        return;
    }

    // The tool-call list must arrive on the FlowToken's payload. If the
    // payload or its toolCalls slot is absent (e.g. Dispatch sent a
    // payload-less token), fail the turn rather than execute an empty batch.
    if (!token.payload || !token.payload->toolCalls) {
        publishFailure(
            AgentError{ErrorCode::InvalidConfiguration,
                       "tool calls are missing"},
            token.generation);
        return;
    }
    // Move the tool-call list out of the edge payload. The payload goes out
    // of scope after this handler returns, so no later handler can re-consume
    // a stale list — the inline .reset() of the old turn-context design is no
    // longer needed.
    std::vector<ToolCall> toolCalls = std::move(*token.payload->toolCalls);

    // Initialize one result slot per call (empty optionals).
    pending.toolCalls = std::move(toolCalls);
    pending.results.assign(pending.toolCalls.size(), std::nullopt);
    pending.cursor = 0;
    pending.pauseKind = PendingToolPauseKind::None;
    pending.pausedToolCallId.clear();
    pending.active = true;

    drain(token.generation);
}

void ToolHandlingNode::drain(std::uint64_t generation) {
    auto& pending = session().turn.pendingToolHandling;
    if (!validateState(generation)) {
        return;
    }

    const auto& deps = dependencies();

    std::vector<std::size_t> segment;
    while (pending.cursor < pending.toolCalls.size()) {
        const std::size_t index = pending.cursor;
        const ToolCall& call = pending.toolCalls[index];

        const auto tool = (deps.tools ? deps.tools->getTool(call.tool_name) : nullptr);
        const bool isHumanInteraction =
            (tool != nullptr && tool->requiresUserInteraction());
        if (isHumanInteraction) {
            if (!executeSegment(segment, generation)) {
                return;
            }
            segment.clear();
            if (!pauseForAskUser(call, generation)) {
                return;
            }
            return;
        }

        const auto inputPermission = (config().tools.permissions && tool)
            ? tool->checkPermissions(call.tool_input)
            : PermissionCheckResult::allow();
        if (inputPermission.isDenied()) {
            pending.results[index] = Result<nlohmann::json>::failure(
                AgentError{ErrorCode::Tool,
                           inputPermission.message.empty()
                               ? ("permission denied: " + call.tool_name)
                               : inputPermission.message,
                           false});
            ++pending.cursor;
            continue;
        }
        if (inputPermission.requiresAsk() &&
            !inputPermission.updated_input.empty()) {
            pending.toolCalls[index].tool_input = inputPermission.updated_input;
        }

        const auto decision = (!config().tools.permissions || !deps.permissions)
            ? agent_engine::PermissionManager::PermissionResult::ALLOW
            : deps.permissions->checkPermission(call.tool_name);

        if (decision == agent_engine::PermissionManager::PermissionResult::ALLOW &&
            !inputPermission.requiresAsk()) {
            segment.push_back(index);
            ++pending.cursor;
            continue;
        }
        if (decision == agent_engine::PermissionManager::PermissionResult::DENY) {
            pending.results[index] = Result<nlohmann::json>::failure(
                AgentError{ErrorCode::Tool, "permission denied: " + call.tool_name, false});
            ++pending.cursor;
            continue;
        }

        if (!executeSegment(segment, generation)) {
            return;
        }
        segment.clear();
        const std::string reason = inputPermission.requiresAsk()
            ? inputPermission.message
            : ("Allow tool '" + call.tool_name + "' to run?");
        if (!pauseForPermission(pending.toolCalls[index], generation, reason)) {
            return;
        }
        return;
    }

    if (!executeSegment(segment, generation)) {
        return;
    }
    finish(generation);
}

bool ToolHandlingNode::executeSegment(const std::vector<std::size_t>& indexes,
                                      std::uint64_t generation) {
    // Nothing to run.
    if (indexes.empty()) {
        return true;
    }

    auto& pending = session().turn.pendingToolHandling;
    const auto& deps = dependencies();

    if (!deps.orchestrator) {
        publishFailure(AgentError{ErrorCode::Tool,
                                  "tool orchestrator not configured", false},
                       generation);
        return false;
    }

    // Build execution requests from the indexed calls.
    std::vector<agent_engine::ToolExecutionRequest> requests;
    requests.reserve(indexes.size());
    for (const std::size_t index : indexes) {
        const ToolCall& call = pending.toolCalls[index];
        ToolExecutionContext context;
        context.request_id = generation;
        context.permission_granted = true;
        context.is_cancelled = [this, generation]() {
            return gate().isCancelled(generation);
        };
        requests.emplace_back(
            call.tool_call_id, call.tool_name, call.tool_input,
            session().turn.queryId, std::move(context));
    }

    // Collect on_complete results by id, then populate the indexed slots.
    std::unordered_map<std::string, Result<nlohmann::json>> collected;
    collected.reserve(requests.size());
    std::unordered_set<std::string> started;
    started.reserve(requests.size());
    std::mutex callbacksMutex;

    agent_engine::ToolOrchestrator::Callbacks cb;
    cb.is_cancelled = [this, generation]() {
        return gate().isCancelled(generation);
    };
    cb.on_start = [this, &started, &callbacksMutex, generation](
                      const agent_engine::ToolExecutionRequest& request) {
        {
            std::lock_guard<std::mutex> lock(callbacksMutex);
            started.insert(request.tool_use_id);
        }
        ToolCall call;
        call.tool_call_id = request.tool_use_id;
        call.tool_name = request.tool_name;
        call.tool_input = request.tool_input;
        publishPublic(
            AgentWorkflowTopics::ToolCallStarted,
            AgentEvent{ToolCallStarted{generation, std::move(call)}});
    };
    // Permission already decided upstream; always allow.
    cb.on_permission = [](const std::string& /*toolName*/,
                          const std::string& /*toolInput*/) {
        return agent_engine::ToolUseDecision::allow();
    };
    cb.on_complete = [this, &collected, &callbacksMutex, gen = generation](
                         const agent_engine::ToolExecutionResult& r) {
        // Ignore stale late results (a concurrent cancel advanced the gate).
        if (!gate().isCurrent(gen)) {
            return;
        }
        nlohmann::json parsed = nlohmann::json::parse(r.result, nullptr, false);
        auto res = r.is_error
            ? Result<nlohmann::json>::failure(AgentError{
                  ErrorCode::Tool,
                  r.error_message.empty() ? ("tool error: " + r.tool_name)
                                           : r.error_message,
                  false})
            : (parsed.is_discarded()
                   ? Result<nlohmann::json>::success(
                         nlohmann::json{{"result", r.result}})
                   : Result<nlohmann::json>::success(std::move(parsed)));
        // Reject unknown or duplicate result IDs (do not overwrite).
        std::lock_guard<std::mutex> lock(callbacksMutex);
        collected.emplace(r.tool_use_id, std::move(res));
    };
    // on_progress left null: progress is surfaced via on_complete results.

    // execute() returns bool but we collect results via on_complete regardless.
    (void)deps.orchestrator->execute(requests, cb);

    // Populate the indexed slots in order. Only accept results whose id
    // matches the call at that index; calls whose result is missing (the
    // orchestrator did not invoke on_complete) get a synthesized failure.
    for (const std::size_t index : indexes) {
        const ToolCall& call = pending.toolCalls[index];
        bool wasStarted = false;
        {
            std::lock_guard<std::mutex> lock(callbacksMutex);
            auto it = collected.find(call.tool_call_id);
            if (it != collected.end()) {
                pending.results[index] = std::move(it->second);
            } else {
                pending.results[index] = Result<nlohmann::json>::failure(
                    AgentError{ErrorCode::Tool,
                               "tool not executed: " + call.tool_name, false});
            }
            wasStarted = started.count(call.tool_call_id) != 0;
        }

        if (!wasStarted) {
            continue;
        }

        ToolCallCompleted completed;
        completed.requestId = generation;
        completed.toolCall = call;
        if (gate().isCancelled(generation)) {
            completed.status = ToolCallStatus::Cancelled;
            completed.error = AgentError{
                gate().cancellationCode(generation),
                "tool call cancelled", false};
        } else if (pending.results[index]->ok()) {
            completed.status = ToolCallStatus::Succeeded;
            completed.result = pending.results[index]->value();
        } else {
            completed.status = ToolCallStatus::Failed;
            completed.error = pending.results[index]->error();
        }
        publishPublic(
            AgentWorkflowTopics::ToolCallCompleted,
            AgentEvent{std::move(completed)});
    }

    if (gate().isCancelled(generation)) {
        publishFailure(
            AgentError{gate().cancellationCode(generation),
                       "cancelled", false},
            generation);
        return false;
    }

    return true;
}

bool ToolHandlingNode::pauseForAskUser(const ToolCall& call,
                                       std::uint64_t generation) {
    // Validate the ask_user arguments first (mirrors HumanInteractionNode).
    // claw ToolCall stores the arguments as a JSON string in tool_input; parse
    // best-effort (an empty object on parse failure).
    nlohmann::json parsedArgs = nlohmann::json::parse(call.tool_input, nullptr, false);

    // Be tolerant of common provider variations. Some OpenAI-compatible
    // models omit a required field that also has a JSON-schema default, emit
    // the C++ field spelling (multiSelect), or follow the legacy tool
    // description and wrap the single question in a `questions` array. The
    // public event contract is flat, so normalize all of those forms here
    // before validating and publishing UserQuestionAsked.
    if (parsedArgs.is_string()) {
        parsedArgs = nlohmann::json::parse(
            parsedArgs.get<std::string>(), nullptr, false);
    }
    if (parsedArgs.is_object() && parsedArgs.contains("questions") &&
        parsedArgs["questions"].is_array() && !parsedArgs["questions"].empty() &&
        parsedArgs["questions"].front().is_object()) {
        parsedArgs = parsedArgs["questions"].front();
    }
    if (parsedArgs.is_object() && !parsedArgs.contains("multi_select")) {
        if (parsedArgs.contains("multiSelect") &&
            parsedArgs["multiSelect"].is_boolean()) {
            parsedArgs["multi_select"] = parsedArgs["multiSelect"];
        } else {
            parsedArgs["multi_select"] = false;
        }
    }
    if (parsedArgs.is_object() && !parsedArgs.contains("header")) {
        parsedArgs["header"] = "Question";
    }
    if (!validateAskUserArgs(parsedArgs)) {
        fail("invalid ask_user arguments", generation);
        return false;
    }

    // Acquire pause ownership BEFORE mutating state or publishing.
    auto pause = gate().tryPause(generation);
    if (!pause.accepted()) {
        // A concurrent cancel moved the gate to Cancelling; do not mutate
        // state or publish.
        return false;
    }

    auto& pending = session().turn.pendingToolHandling;
    pending.pauseKind = PendingToolPauseKind::AskUser;
    pending.pausedToolCallId = call.tool_call_id;

    // Decode the ask_user schema once at the source so subscribers (CLI, tests)
    // read structured fields instead of re-parsing tool_input. Mirrors the
    // validateAskUserArgs contract + AskUserQuestionTool::getInfo schema: a
    // flat object {question, header, options[], multi_select}.
    publishPublic(
        AgentWorkflowTopics::ToolCallStarted,
        AgentEvent{ToolCallStarted{generation, call}});

    UserQuestionAsked asked;
    asked.requestId = generation;
    asked.toolCall = call;
    asked.header = parsedArgs["header"].get<std::string>();
    asked.question = parsedArgs["question"].get<std::string>();
    if (parsedArgs["options"].is_array()) {
        for (const auto& opt : parsedArgs["options"]) {
            UserQuestionOption o;
            if (opt.is_string()) {
                o.label = opt.get<std::string>();
                o.value = o.label;
            } else if (opt.is_object()) {
                if (opt.contains("label") && opt["label"].is_string()) {
                    o.label = opt["label"].get<std::string>();
                } else if (opt.contains("value") &&
                           opt["value"].is_string()) {
                    o.label = opt["value"].get<std::string>();
                }
                if (opt.contains("value") && opt["value"].is_string()) {
                    o.value = opt["value"].get<std::string>();
                }
                if (opt.contains("description") &&
                    opt["description"].is_string()) {
                    o.description = opt["description"].get<std::string>();
                }
            }
            if (o.label.empty() && !o.value.empty()) {
                o.label = o.value;
            }
            asked.options.push_back(std::move(o));
        }
    }

    publishPublic(AgentWorkflowTopics::UserQuestion,
                  AgentEvent{std::move(asked)});
    return true;
}

bool ToolHandlingNode::pauseForPermission(const ToolCall& call,
                                          std::uint64_t generation,
                                          std::string reason) {
    // Acquire pause ownership BEFORE mutating state or publishing.
    auto pause = gate().tryPause(generation);
    if (!pause.accepted()) {
        // A concurrent cancel moved the gate to Cancelling; do not mutate
        // state or publish.
        return false;
    }

    auto& pending = session().turn.pendingToolHandling;
    pending.pauseKind = PendingToolPauseKind::ToolPermission;
    pending.pausedToolCallId = call.tool_call_id;

    ToolPermissionRequested requested;
    requested.requestId = generation;
    requested.toolCall = call;
    if (dependencies().permissions) {
        requested.level = dependencies().permissions->getRule(call.tool_name).level;
    }
    requested.reason = std::move(reason);
    publishPublic(AgentWorkflowTopics::ToolPermission,
                  AgentEvent{std::move(requested)});
    return true;
}

void ToolHandlingNode::handleResume(ResumeRequested& event) {
    auto& p = session().turn.pendingToolHandling;
    if (!gate().isCurrent(event.generation) || !p.active || !p.isPaused() ||
        p.cursor >= p.toolCalls.size() ||
        p.toolCalls[p.cursor].tool_call_id != p.pausedToolCallId) {
        return;
    }

    const std::size_t index = p.cursor;
    const auto kind = p.pauseKind;
    p.pauseKind = PendingToolPauseKind::None;
    p.pausedToolCallId.clear();

    if (kind == PendingToolPauseKind::AskUser) {
        p.results[index] = Result<nlohmann::json>::success({
            {"answer", event.answer.text},
            {"selected_values", event.answer.selectedValues}
        });
        publishPublic(
            AgentWorkflowTopics::ToolCallCompleted,
            AgentEvent{ToolCallCompleted{
                event.generation,
                p.toolCalls[index],
                ToolCallStatus::Succeeded,
                p.results[index]->value(),
                std::nullopt}});
        ++p.cursor;
        drain(event.generation);
        return;
    }

    // ToolPermission resume: the user's answer carries the allow/deny
    // decision for the paused call.
    const bool allow = event.answer.text == "allow" ||
        std::find(event.answer.selectedValues.begin(),
                  event.answer.selectedValues.end(), "allow") !=
            event.answer.selectedValues.end();
    if (!allow) {
        const auto& call = p.toolCalls[index];
        p.results[index] = Result<nlohmann::json>::failure(
            AgentError{ErrorCode::Tool,
                       "permission denied: " + call.tool_name, false});
        ++p.cursor;
        drain(event.generation);
        return;
    }

    ++p.cursor;
    if (!executeSegment({index}, event.generation)) {
        return;
    }
    drain(event.generation);
}

void ToolHandlingNode::handleCancel(CancelRequested& event) {
    // Reject stale generations.
    if (!gate().isCurrent(event.generation)) {
        return;
    }

    auto& pending = session().turn.pendingToolHandling;
    if (pending.active && pending.pauseKind == PendingToolPauseKind::AskUser &&
        pending.cursor < pending.toolCalls.size()) {
        const auto& call = pending.toolCalls[pending.cursor];
        publishPublic(
            AgentWorkflowTopics::ToolCallCompleted,
            AgentEvent{ToolCallCompleted{
                event.generation,
                call,
                ToolCallStatus::Cancelled,
                nlohmann::json{},
                AgentError{gate().cancellationCode(event.generation),
                           "tool call cancelled", false}}});
    }

    // ErrorNode remains the sole rollback owner: do NOT append partial
    // history on cancellation. Route through publishFailure so ErrorNode
    // rolls back the turn with the gate's cancellation code.
    publishFailure(
        AgentError{gate().cancellationCode(event.generation), "cancelled", false},
        event.generation);
}

void ToolHandlingNode::finish(std::uint64_t generation) {
    auto& pending = session().turn.pendingToolHandling;

    // Verify all slots are populated (each optional has a value).
    for (const auto& slot : pending.results) {
        if (!slot.has_value()) {
            fail("incomplete tool results", generation);
            return;
        }
    }

    // Build all tool-role messages in model order.
    std::vector<agent_engine::Message> committed;
    committed.reserve(pending.toolCalls.size());
    for (std::size_t i = 0; i < pending.toolCalls.size(); ++i) {
        const ToolCall& call = pending.toolCalls[i];
        const Result<nlohmann::json>& result = *pending.results[i];
        nlohmann::json payload = result.ok()
            ? nlohmann::json{{"ok", true}, {"result", result.value()}}
            : nlohmann::json{{"ok", false}, {"error", result.error().message}};
        agent_engine::Message msg(
            agent_engine::MessageRole::TOOL, payload.dump());
        msg.tool_call_id = call.tool_call_id;
        msg.tool_name = call.tool_name;
        committed.push_back(std::move(msg));
    }

    // Round-limit check (this whole batch counts as one tool round).
    if (session().turn.toolRoundCount + 1 > config().maxToolRounds) {
        fail("tool_round_limit_exceeded", generation);
        return;
    }
    ++session().turn.toolRoundCount;

    // Atomic history commit: append all results together, then clear state.
    for (auto& msg : committed) {
        session().messages.push_back(std::move(msg));
    }
    pending.reset();

    // Emit the unified main-flow advance edge. The loop-back to history
    // maintenance (History node) subscribes to the "FlowToken" label and
    // re-runs trim on the freshly appended tool-round messages.
    publishEdge<FlowToken>("FlowToken", FlowToken{generation});
}

void ToolHandlingNode::fail(std::string message, std::uint64_t generation,
                            ErrorCode code) {
    publishFailure(AgentError{code, std::move(message), false}, generation);
}

bool ToolHandlingNode::validateState(std::uint64_t generation) {
    return gate().isCurrent(generation);
}

bool ToolHandlingNode::validateAskUserArgs(const nlohmann::json& args) {
    if (!args.is_object()) {
        return false;
    }
    if (!args.contains("question") || !args["question"].is_string()) {
        return false;
    }
    if (!args.contains("header") || !args["header"].is_string()) {
        return false;
    }
    if (!args.contains("options") || !args["options"].is_array()) {
        return false;
    }
    if (!args.contains("multi_select") || !args["multi_select"].is_boolean()) {
        return false;
    }
    return true;
}

}  // namespace agent_engine
