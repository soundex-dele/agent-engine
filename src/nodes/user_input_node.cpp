#include "agent_engine/nodes/user_input_node.h"

#include <string>
#include <utility>

#include "agent_engine/core/types.h"  // agent_engine::Message, MessageRole

namespace agent_engine {

UserInputNode::UserInputNode(std::string name, graphflow::core::EventBus* bus,
                             graphflow::core::Blackboard* blackboard,
                             std::shared_ptr<AgentRuntimeContext> context,
                             const nlohmann::json& /*params*/)
    : AgentWorkflowNode(std::move(name), bus, blackboard, std::move(context)) {}

bool UserInputNode::subscribeInputs() {
    // Ingress: subscribe to SubmitRequested on the MAIN bus under
    // AgentWorkflowTopics::Submit. The node is owned by the PubSubPipeline
    // (shared_ptr) which outlives the EventBus and its subscriptions.
    if (m_eventBus == nullptr) {
        return false;
    }
    m_eventBus->subscribeAll<SubmitRequested>(
        std::string(AgentWorkflowTopics::Submit),
        [this](SubmitRequested& event) {
            handleSubmit(event);
        });
    return true;
}

void UserInputNode::handleSubmit(SubmitRequested& event) {
    // Reject stale generations (a submit for a turn that is no longer active).
    if (!gate().isCurrent(event.generation)) {
        return;
    }

    // Begin the turn (snapshot messages, reset turn context, Idle->Running).
    // The facade's gate.trySubmit() already admitted this turn, so the session
    // is Idle/Created and beginTurn() is safe.
    session().beginTurn();
    session().turn.systemPromptOverride = event.request.systemPrompt;
    session().turn.preloadedSkills = event.request.preloadSkills;

    // Append the user message to the conversation history so downstream context
    // maintenance (History/Compact/FRC) operates on a history that already
    // contains this turn's user input.
    session().messages.push_back(
        agent_engine::Message(agent_engine::MessageRole::USER,
                                   event.request.text));

    // Emit the unified main-flow advance edge. Downstream maintenance nodes
    // (QueryInitialization, Skill, History, Compact, FRC) subscribe to the
    // "FlowToken" label and advance the turn by pulling payload data from the
    // turn context by reference.
    publishEdge<FlowToken>("FlowToken", FlowToken{event.generation});

    // Side edge: request an initial transcript snapshot at turn start so the
    // TranscriptPersistenceNode captures the pre-loop state (Task 11). Replaces
    // the legacy condition="snapshot" FlowToken side edge with the unified
    // condition="snapshot" FlowToken typed branch event.
    publishEdge<FlowToken>(
        "FlowToken", FlowToken{event.generation}, "snapshot");
}

}  // namespace agent_engine
