#ifndef AGENT_WORKFLOW_NODES_TOOL_HANDLING_NODE_H
#define AGENT_WORKFLOW_NODES_TOOL_HANDLING_NODE_H

#include <nlohmann/json.hpp>
#include "agent_engine/nodes/agent_workflow_node.h"

namespace agent_engine {

// The unified tool-handling node. Consumes the main-flow FlowToken (the
// complete ordered tool-call list is pulled from the token's payload —
// payload->toolCalls — set by AssistantDispatchNode), plus the ResumeRequested
// / CancelRequested ingress payloads for ask_user resume. Drives an explicit
// pause/resume state machine for permission gating, ask_user pauses, and
// ordered batch execution. On success emits a FlowToken (the loop-back to
// history maintenance, matching History's FlowToken subscription); on failure
// it routes through publishFailure(), which packs the error into a FlowPayload
// and emits a condition="error" FlowToken.
class ToolHandlingNode final : public AgentWorkflowNode {
public:
    ToolHandlingNode(std::string name, graphflow::core::EventBus* bus,
                     graphflow::core::Blackboard* blackboard,
                     std::shared_ptr<AgentRuntimeContext> context,
                     const nlohmann::json& params = {});
    bool subscribeInputs() override;

private:
    void handleRequested(FlowToken& token);
    void handleResume(ResumeRequested& event);
    void handleCancel(CancelRequested& event);
    void drain(std::uint64_t generation);
    bool executeSegment(const std::vector<std::size_t>& indexes,
                        std::uint64_t generation);
    bool pauseForAskUser(const ToolCall& call, std::uint64_t generation);
    bool pauseForPermission(const ToolCall& call, std::uint64_t generation,
                            std::string reason);
    bool validateState(std::uint64_t generation);
    void finish(std::uint64_t generation);
    void fail(std::string message, std::uint64_t generation,
              ErrorCode code = ErrorCode::Tool);
    static bool validateAskUserArgs(const nlohmann::json& args);
};

}  // namespace agent_engine
#endif
