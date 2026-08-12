#ifndef EXAMPLES_AGENT_WORKFLOW_CLI_H
#define EXAMPLES_AGENT_WORKFLOW_CLI_H

#include <condition_variable>
#include <functional>
#include <iostream>
#include <mutex>
#include <optional>
#include <string>
#include <variant>

#include "agent_engine/agent_engine.h"  // AgentEngine
#include "agent_engine/runtime/agent_events.h"   // AgentId, AgentEngineEvent, AgentEvent + variants, UserRequest
#include "agent_engine/runtime/workflow_api_types.h"  // SubmitResult, ResumeResult, UserAnswer

namespace agent_engine {

// ============================================================================
// Overloaded
// ============================================================================
//
// The standard C++17 visitor helper: a struct derived from a pack of lambda
// types, exposing a templated operator() so a single object can be passed to
// std::visit over a variant. Kept here (rather than pulled into a detail
// header) so main() and any tests can use it with the AgentEvent variant.
template <class... Ts>
struct Overloaded : Ts... {
    using Ts::operator()...;
};
// Deduction guide so `Overloaded{a, b, c}` works without spelling the types.
template <class... Ts>
Overloaded(Ts...) -> Overloaded<Ts...>;

// ============================================================================
// AgentWorkflowCli
// ============================================================================
//
// A terminal loop driven by AgentEngineEvents. It consumes the
// AgentEngine public API only (createAgent/submit/resume/cancel/
// destroyAgent/subscribe/stop are driven from main(); run() uses submit/
// resume). I/O is injected (istream/ostream) so the class is unit-testable
// without a real terminal: a test can feed scripted lines through an
// istringstream and assert on an ostringstream, with a fake manager.
//
// Threading model:
//   - run() executes on the caller thread. It submits user input, then blocks
//     on a condition variable waiting for the current turn's terminal event.
//   - The manager subscription callback (handleAgentEngineEvent, set up by main())
//     executes on the workflow's worker thread. It displays the event (via
//     showQuestion/showResponse/showError) and then stores the event in
//     pendingEvent_ under mutex_ and notifies cv_. run() wakes and consumes
//     the event under the lock.
//
// One-active-turn semantics:
//   - After a submit() returns Accepted, run() does NOT read more input until
//     the turn's terminal event (RequestCompleted / RequestFailed) arrives.
//   - A UserQuestionAsked event is a mid-turn pause: run() shows the question,
//     reads the user's answer, calls resume(), then goes back to waiting for
//     the terminal event.
//   - A submit() that returns Busy means a turn is in progress; run() prints a
//     busy notice and returns to waiting for the terminal event (it does not
//     re-read input).
class AgentWorkflowCli {
public:
    // Construct with a reference to the manager and the I/O streams to use.
    // The manager and streams must outlive the CLI.
    AgentWorkflowCli(AgentEngine& manager, std::istream& in,
                     std::ostream& out);

    // Run the interactive loop for the given agent id. Blocks reading lines
    // from `in` until "exit" or EOF. Each non-empty line is submitted as a
    // user request; the loop then waits for the turn's terminal event or a
    // mid-turn question before prompting again. Not re-entrant: a single CLI
    // drives a single agent.
    void run(const AgentId& agentId);

    // Single callback entry for a AgentEngineEvent subscription. main() wires the
    // manager subscription to this method. It dispatches the event to the
    // appropriate show* helper AND stores + notifies run() (under mutex_/cv_)
    // so run()'s blocked wait wakes. Events for other agents are ignored.
    void handleAgentEngineEvent(const AgentEngineEvent& event);

    // Display helpers (also called from handleAgentEngineEvent). Kept public so
    // tests can assert display output directly without driving the full loop.
    void showQuestion(const UserQuestionAsked& question);
    void showPermission(const ToolPermissionRequested& permission);
    void showResponse(const RequestCompleted& completed);
    void showError(const RequestFailed& failed);
    void showProgress(const RequestProgress& progress);
    void showToolStarted(const ToolCallStarted& started);
    void showToolCompleted(const ToolCallCompleted& completed);
    void showCancellation(const CancellationRequested& cancel);
    void showCancelled(const RequestCancelled& cancelled);
    void showRequestStarted(const RequestStarted& started);
    void showAgentCreated(const AgentCreated& created);
    void showAgentDestroyed(const AgentDestroyed& destroyed);

private:
    // Wait until pendingEvent_ holds an event for the current turn (question or
    // terminal), consuming and returning it. Returns empty when the loop
    // should give up (e.g. stream EOF while waiting). Called under cv_ wait.
    std::optional<AgentEvent> waitForEvent();

    // Read a 1-based option index from in_ for an ask_user question with
    // `optionCount` options. Returns 0 on EOF. Cooerces out-of-range input to
    // 0 (which run() treats as "no selection").
    int readOptionIndex(int optionCount);

    bool readPermissionDecision();

    AgentEngine& manager_;
    std::istream& in_;
    std::ostream& out_;

    // Synchronization between the subscription callback (worker thread) and
    // run() (caller thread). pendingEvent_ holds the most recent event run()
    // has not yet consumed; it is set under mutex_ and notified via cv_.
    std::mutex mutex_;
    std::condition_variable cv_;
    std::optional<AgentEvent> pendingEvent_;
};

}  // namespace agent_engine
#endif  // EXAMPLES_AGENT_WORKFLOW_CLI_H
