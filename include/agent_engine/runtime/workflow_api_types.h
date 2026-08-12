#pragma once
#include <string>
#include <vector>

namespace agent_engine {

enum class SubmitStatus { Accepted, Busy, Stopped, AgentNotFound };
struct SubmitResult { SubmitStatus status = SubmitStatus::Busy; };

struct UserAnswer {
    std::string text;
    std::vector<std::string> selectedValues;
};

enum class ResumeStatus {
    Accepted, NotWaitingForUser, AlreadyResolved, Cancelled, Stopped,
    AgentNotFound
};
struct ResumeResult {
    ResumeStatus status = ResumeStatus::NotWaitingForUser;
};

enum class CancelStatus { Accepted, NotRunning, Stopped, AgentNotFound };
struct CancelResult { CancelStatus status = CancelStatus::NotRunning; };

enum class DestroyStatus { Accepted, AgentNotFound, Stopped };
struct DestroyResult { DestroyStatus status = DestroyStatus::AgentNotFound; };

}  // namespace agent_engine
