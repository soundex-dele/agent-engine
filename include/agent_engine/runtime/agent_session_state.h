#ifndef AGENT_WORKFLOW_RUNTIME_AGENT_SESSION_STATE_H
#define AGENT_WORKFLOW_RUNTIME_AGENT_SESSION_STATE_H

#include <cstddef>
#include <vector>

#include "agent_engine/core/types.h"  // agent_engine::Message
#include "agent_engine/runtime/agent_turn_context.h"

namespace agent_engine {

// ============================================================================
// AgentSessionState
// ============================================================================
//
// Mutable session-scoped business data for a single agent workflow. Holds the
// conversation message history and the current turn context.
//
// NOTE: Session lifecycle status is NO LONGER tracked here. The
// AgentExecutionGate is the single lifecycle authority: every state transition
// (Running/WaitingForUser/Idle/Cancelling/Stopped) is decided by the gate
// BEFORE any session mutation occurs. The transaction methods below perform
// only business-data mutation (snapshot/keep/truncate messages and reset the
// per-turn context); legality is decided by the gate first.
//
// Turn lifecycle (data responsibilities only):
//   beginTurn()    -> snapshot messages.size(), reset turn ctx
//   commitTurn()  -> clear turn ctx (keep messages added this turn)
//   rollbackTurn()-> truncate messages to snapshot, clear turn ctx
//
// A turn is the unit of work between a user request and the agent's response
// (which may include zero or more tool-call rounds and an optional mid-turn
// question to the user).
struct AgentSessionState {
    // Conversation history. Now stored as agent_engine::Message (the
    // canonical runtime representation). Call sites that previously appended
    // workflow OpenAI-shape ChatMessage now convert via the claw_type_adapters
    // at the append site (see message_assembly_node, assistant_dispatch_node,
    // tool_result_node, user_answer_node).
    std::vector<agent_engine::Message> messages;
    AgentTurnContext turn;                  // Current turn context.

    // ----------------------------------------------------------------------
    // Begin a new turn.
    //
    // Captures the current messages size as a rollback point and resets the
    // per-turn context. Legality (Idle/Created -> Running) is decided by the
    // AgentExecutionGate first; this method performs only data mutation.
    // ----------------------------------------------------------------------
    void beginTurn() {
        turn.reset(messages.size());
    }

    // ----------------------------------------------------------------------
    // Commit the current turn, keeping any messages added during it.
    //
    // Clears the turn context. Legality (terminal success transition) is
    // decided by the AgentExecutionGate first; this method performs only data
    // mutation.
    // ----------------------------------------------------------------------
    void commitTurn() {
        turn.reset(0);
    }

    // ----------------------------------------------------------------------
    // Roll back the current turn, discarding any messages added during it.
    //
    // Truncates `messages` back to the size captured at beginTurn() and clears
    // the turn context. Legality (terminal failure transition) is decided by
    // the AgentExecutionGate first; this method performs only data mutation.
    // ----------------------------------------------------------------------
    void rollbackTurn() {
        if (turn.messageSnapshotPos <= messages.size()) {
            messages.resize(turn.messageSnapshotPos);
        }
        turn.reset(0);
    }
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_RUNTIME_AGENT_SESSION_STATE_H
