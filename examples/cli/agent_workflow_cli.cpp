#include "agent_workflow_cli.h"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <string>

namespace agent_engine {

AgentWorkflowCli::AgentWorkflowCli(AgentEngine& manager,
                                   std::istream& in, std::ostream& out)
    : manager_(manager), in_(in), out_(out) {}

void AgentWorkflowCli::run(const AgentId& agentId) {
    std::string line;
    while (true) {
        // Step 1: prompt and read a line.
        out_ << "> " << std::flush;
        if (!std::getline(in_, line)) {
            // EOF on the input stream — exit the loop.
            break;
        }
        if (line == "exit" || line == "quit") {
            break;
        }
        // Step 2: skip empty lines.
        if (line.empty()) {
            continue;
        }

        // Step 3: submit the user request.
        const auto submitResult =
            manager_.submit(agentId, UserRequest{line});
        if (submitResult.status == SubmitStatus::Busy) {
            // A turn is already in progress. Don't read more input until the
            // terminal event for the in-flight turn arrives.
            out_ << "[busy: a turn is in progress, waiting...]\n" << std::flush;
            waitForEvent();  // drain the terminal event
            continue;
        }
        if (submitResult.status == SubmitStatus::Stopped) {
            out_ << "[session stopped]\n" << std::flush;
            break;
        }
        if (submitResult.status == SubmitStatus::AgentNotFound) {
            out_ << "[error: agent not found: " << agentId << "]\n"
                 << std::flush;
            break;
        }
        // Accepted — fall through to waiting for the turn's events.

        // Step 4: wait for the current turn's terminal event, handling
        // mid-turn UserQuestionAsked pauses along the way.
        while (true) {
            auto event = waitForEvent();
            if (!event.has_value()) {
                // Input EOF while waiting (no way to answer a question or
                // continue). Bail out of the loop.
                return;
            }

            if (std::holds_alternative<UserQuestionAsked>(*event)) {
                // The question was already displayed by handleAgentEngineEvent.
                // Read the user's answer index and resume.
                const auto& question =
                    std::get<UserQuestionAsked>(*event);
                const int optionCount =
                    static_cast<int>(question.options.size());
                const int idx = readOptionIndex(optionCount);
                if (idx <= 0) {
                    // No usable selection (EOF or invalid). Cancel the turn so
                    // the agent is not left paused forever.
                    manager_.cancel(agentId);
                    break;
                }

                // Map the 1-based index to the option's value.
                std::string selectedValue;
                std::string answerText;
                if (idx >= 1 && idx <= optionCount) {
                    const auto& opt = question.options[idx - 1];
                    selectedValue = opt.value;
                    answerText = opt.label.empty() ? opt.value : opt.label;
                }
                if (answerText.empty()) {
                    answerText = selectedValue;
                }

                manager_.resume(agentId,
                                UserAnswer{answerText, {selectedValue}});
                // Loop back to wait for the terminal event.
                continue;
            }

            if (std::holds_alternative<ToolPermissionRequested>(*event)) {
                const bool allow = readPermissionDecision();
                manager_.resume(agentId,
                                UserAnswer{allow ? "allow" : "deny",
                                           {allow ? "allow" : "deny"}});
                continue;
            }

            if (std::holds_alternative<RequestCompleted>(*event) ||
                std::holds_alternative<RequestFailed>(*event)) {
                // Terminal event. The response/error was already displayed by
                // handleAgentEngineEvent. Break to prompt for the next turn.
                break;
            }
            // RequestStarted or anything else: ignore and keep waiting.
        }
    }
}

void AgentWorkflowCli::handleAgentEngineEvent(const AgentEngineEvent& event) {
    if (event.agentId.empty()) {
        return;
    }
    // Dispatch to the display helper for each event kind.
    std::visit(Overloaded{
        [&](const UserQuestionAsked& q) { showQuestion(q); },
        [&](const ToolPermissionRequested& p) { showPermission(p); },
        [&](const RequestCompleted& c) { showResponse(c); },
        [&](const RequestFailed& e) { showError(e); },
        [&](const RequestStarted& s) { showRequestStarted(s); },
        [&](const RequestProgress& p) { showProgress(p); },
        [&](const ToolCallStarted& s) { showToolStarted(s); },
        [&](const ToolCallCompleted& c) { showToolCompleted(c); },
        [&](const CancellationRequested& c) { showCancellation(c); },
        [&](const RequestCancelled& c) { showCancelled(c); },
        [&](const AgentCreated& c) { showAgentCreated(c); },
        [&](const AgentDestroyed& d) { showAgentDestroyed(d); }
    }, event.event);

    // Store only the events run() needs to act on (question / completed /
    // failed); the rest are pure observations, so run() does not wake
    // spuriously on a mid-turn progress / tool / lifecycle delta.
    if (!std::holds_alternative<UserQuestionAsked>(event.event) &&
        !std::holds_alternative<ToolPermissionRequested>(event.event) &&
        !std::holds_alternative<RequestCompleted>(event.event) &&
        !std::holds_alternative<RequestFailed>(event.event)) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        pendingEvent_ = event.event;
    }
    cv_.notify_all();
}

void AgentWorkflowCli::showPermission(
    const ToolPermissionRequested& permission) {
    out_ << "\n[Permission] " << permission.reason << "\n"
         << "Tool: " << permission.toolCall.tool_name << "\n"
         << "Input: " << permission.toolCall.tool_input << "\n"
         << "Allow? [y/N]: " << std::flush;
}

void AgentWorkflowCli::showQuestion(const UserQuestionAsked& question) {
    out_ << "\n[" << question.header << "]\n";
    if (!question.question.empty()) {
        out_ << question.question << "\n";
    }
    for (std::size_t i = 0; i < question.options.size(); ++i) {
        const auto& opt = question.options[i];
        out_ << "  " << (i + 1) << ". " << opt.label;
        if (!opt.description.empty()) {
            out_ << " - " << opt.description;
        }
        out_ << "\n";
    }
    out_ << "Enter option number: " << std::flush;
}

void AgentWorkflowCli::showResponse(const RequestCompleted& completed) {
    out_ << "\n[assistant]\n" << completed.content << "\n";
    if (completed.usage.total_tokens > 0) {
        out_ << "[tokens: prompt=" << completed.usage.prompt_tokens
             << " completion=" << completed.usage.completion_tokens
             << " total=" << completed.usage.total_tokens << "]\n";
    }
    out_ << std::flush;
}

void AgentWorkflowCli::showProgress(const RequestProgress& progress) {
    // Mid-turn progress: a thinking/content delta. Print inline without
    // disrupting the prompt so a non-streaming subscriber can see the model
    // working. (Non-streaming emits one whole-content Content delta; the
    // category label distinguishes thinking from content.)
    const char* label = "content";
    switch (progress.category) {
        case ProgressCategory::Thinking: label = "thinking"; break;
        case ProgressCategory::Content: label = "content"; break;
        case ProgressCategory::Tool: label = "tool"; break;
        case ProgressCategory::Compact: label = "compact"; break;
        case ProgressCategory::Skill: label = "skill"; break;
        case ProgressCategory::Persistence: label = "persistence"; break;
        case ProgressCategory::Warning: label = "warning"; break;
    }
    if (!progress.text.empty()) {
        out_ << "[" << label << "] " << progress.text << "\n" << std::flush;
    }
}

void AgentWorkflowCli::showError(const RequestFailed& failed) {
    out_ << "\n[error] " << failed.error.message;
    if (failed.error.httpStatus != 0) {
        out_ << " (HTTP " << failed.error.httpStatus << ")";
    }
    if (!failed.error.requestId.empty()) {
        out_ << " [request-id: " << failed.error.requestId << "]";
    }
    out_ << "\n" << std::flush;
}

void AgentWorkflowCli::showToolStarted(const ToolCallStarted& started) {
    out_ << "[tool] " << started.toolCall.tool_name << " (id="
         << started.toolCall.tool_call_id << ")\n" << std::flush;
}

void AgentWorkflowCli::showToolCompleted(const ToolCallCompleted& completed) {
    const char* status = "done";
    switch (completed.status) {
        case ToolCallStatus::Succeeded: status = "done"; break;
        case ToolCallStatus::Failed: status = "failed"; break;
        case ToolCallStatus::Cancelled: status = "cancelled"; break;
    }
    out_ << "[tool:" << status << "] " << completed.toolCall.tool_name
         << " (id=" << completed.toolCall.tool_call_id << ")";
    if (completed.status == ToolCallStatus::Failed && completed.error) {
        out_ << " — " << completed.error->message;
    }
    out_ << "\n" << std::flush;
}

void AgentWorkflowCli::showCancellation(const CancellationRequested& cancel) {
    out_ << "[cancelling request " << cancel.requestId << "]\n" << std::flush;
}

void AgentWorkflowCli::showCancelled(const RequestCancelled& cancelled) {
    out_ << "[cancelled] request " << cancelled.requestId << "\n" << std::flush;
}

void AgentWorkflowCli::showRequestStarted(const RequestStarted& started) {
    out_ << "[request " << started.requestId << " started]\n" << std::flush;
}

void AgentWorkflowCli::showAgentCreated(const AgentCreated& created) {
    if (created.parentAgentId) {
        out_ << "[agent created (parent=" << *created.parentAgentId << ")]\n";
    } else {
        out_ << "[agent created]\n";
    }
    out_ << std::flush;
}

void AgentWorkflowCli::showAgentDestroyed(const AgentDestroyed& destroyed) {
    const char* reason = "explicit";
    switch (destroyed.reason) {
        case AgentDestroyReason::Explicit: reason = "explicit"; break;
        case AgentDestroyReason::EngineStopped: reason = "engine-stopped"; break;
        case AgentDestroyReason::ParentCompleted: reason = "parent-completed"; break;
    }
    out_ << "[agent destroyed (" << reason << ")]\n" << std::flush;
}

std::optional<AgentEvent> AgentWorkflowCli::waitForEvent() {
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait(lock, [this] { return pendingEvent_.has_value(); });
    // After wait, pendingEvent_ is guaranteed set (spurious wakeups handled
    // by the predicate). Consume it.
    AgentEvent event = std::move(*pendingEvent_);
    pendingEvent_.reset();
    return event;
}

int AgentWorkflowCli::readOptionIndex(int optionCount) {
    std::string line;
    if (!std::getline(in_, line)) {
        return 0;  // EOF
    }
    // Trim leading/trailing whitespace.
    size_t start = line.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) {
        return 0;  // blank line
    }
    size_t end = line.find_last_not_of(" \t\r\n");
    std::string token = line.substr(start, end - start + 1);

    try {
        int idx = std::stoi(token);
        if (idx >= 1 && idx <= optionCount) {
            return idx;
        }
        return 0;  // out of range
    } catch (...) {
        return 0;  // not a number
    }
}

bool AgentWorkflowCli::readPermissionDecision() {
    std::string line;
    if (!std::getline(in_, line)) {
        return false;
    }
    std::transform(line.begin(), line.end(), line.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return line == "y" || line == "yes" || line == "allow";
}

}  // namespace agent_engine
