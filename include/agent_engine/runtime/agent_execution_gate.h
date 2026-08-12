#pragma once
#include <cstdint>
#include <mutex>
#include "agent_engine/runtime/workflow_api_types.h"
#include "agent_engine/protocol/result.h"

namespace agent_engine {

enum class AgentExecutionState { Idle, Running, WaitingForUser, Cancelling, Stopped };

template <typename Result>
struct Admission {
    Result result;
    std::uint64_t generation = 0;
    AgentExecutionState previousState = AgentExecutionState::Idle;
};

// Outcome of an explicit terminal/lifecycle transition attempted on the gate.
enum class GateTransitionStatus {
    Accepted,           // The caller acquired the transition; it owns the outcome.
    StaleGeneration,    // The supplied generation no longer matches the gate's.
    InvalidState,       // The current state does not permit this transition.
    AlreadyResolved     // A terminal outcome for this generation was already consumed.
};

struct GateTransitionResult {
    GateTransitionStatus status = GateTransitionStatus::InvalidState;
    std::uint64_t generation = 0;
    ErrorCode cancellationCode = ErrorCode::Cancelled;
    bool accepted() const noexcept {
        return status == GateTransitionStatus::Accepted;
    }
};

// Result of stopping the gate. `firstStop` is true only on the call that
// actually transitions the gate into Stopped. `activeTurn` is true when an
// active turn (Running or WaitingForUser) was interrupted by the stop — in
// that case the gate also mints one stopped-failure token for the ErrorNode
// to consume via consumeStoppedFailure().
struct StopAdmission {
    bool firstStop = false;
    bool activeTurn = false;
    std::uint64_t generation = 0;
};

class AgentExecutionGate {
public:
    Admission<SubmitResult> trySubmit() {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_state == AgentExecutionState::Stopped) return {{SubmitStatus::Stopped}, m_generation};
        if (m_state != AgentExecutionState::Idle) return {{SubmitStatus::Busy}, m_generation};
        m_state = AgentExecutionState::Running;
        m_cancelled = false;
        m_cancellationCode = ErrorCode::Cancelled;
        // A freshly submitted generation has a pending terminal outcome not
        // yet resolved; clear any stale stopped-failure token from the
        // previous (stopped-then-restarted) lifecycle.
        m_terminalPending = true;
        m_stoppedFailurePending = false;
        return {{SubmitStatus::Accepted}, ++m_generation};
    }

    Admission<ResumeResult> tryResume() {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_state == AgentExecutionState::Stopped) return {{ResumeStatus::Stopped}, m_generation};
        if (m_state == AgentExecutionState::Cancelling) return {{ResumeStatus::Cancelled}, m_generation};
        if (m_state != AgentExecutionState::WaitingForUser) return {{ResumeStatus::NotWaitingForUser}, m_generation};
        m_state = AgentExecutionState::Running;
        return {{ResumeStatus::Accepted}, m_generation};
    }

    Admission<CancelResult> tryCancel(ErrorCode reason = ErrorCode::Cancelled) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_state == AgentExecutionState::Stopped) return {{CancelStatus::Stopped}, m_generation};
        if (m_state == AgentExecutionState::Idle) return {{CancelStatus::NotRunning}, m_generation};
        if (m_state == AgentExecutionState::Cancelling) {
            return {{CancelStatus::Accepted}, m_generation,
                    AgentExecutionState::Cancelling};
        }
        AgentExecutionState prev = m_state;
        m_state = AgentExecutionState::Cancelling;
        m_cancelled = true;
        m_cancellationCode = reason;
        return {{CancelStatus::Accepted}, m_generation, prev};
    }

    // --- New explicit terminal transition operations -----------------------

    // Running -> Idle. Only the caller that successfully acquires this owns
    // the terminal success outcome.
    GateTransitionResult tryCompleteSuccess(std::uint64_t generation) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (generation != m_generation) return {GateTransitionStatus::StaleGeneration, m_generation};
        if (m_state != AgentExecutionState::Running) return {GateTransitionStatus::InvalidState, m_generation};
        m_state = AgentExecutionState::Idle;
        m_terminalPending = false;
        m_cancelled = false;
        return {GateTransitionStatus::Accepted, m_generation, ErrorCode::Cancelled};
    }

    // Running | WaitingForUser | Cancelling -> Idle. Carries the cancellation
    // code (Cancelled or Stopped) when invoked from a Cancelling state so the
    // owner can publish the appropriate failure reason.
    GateTransitionResult tryCompleteFailure(std::uint64_t generation) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (generation != m_generation) return {GateTransitionStatus::StaleGeneration, m_generation};
        if (m_state != AgentExecutionState::Running &&
            m_state != AgentExecutionState::WaitingForUser &&
            m_state != AgentExecutionState::Cancelling) {
            return {GateTransitionStatus::InvalidState, m_generation};
        }
        if (!m_terminalPending) return {GateTransitionStatus::AlreadyResolved, m_generation};
        ErrorCode code = m_cancellationCode;
        m_state = AgentExecutionState::Idle;
        m_terminalPending = false;
        m_cancelled = false;
        return {GateTransitionStatus::Accepted, m_generation, code};
    }

    // Consumes the one stopped-failure token minted by stopWithAdmission() for
    // an active turn. Does NOT leave Stopped. Lets the ErrorNode publish
    // exactly one RequestFailed{Stopped} for a stopped active turn.
    GateTransitionResult consumeStoppedFailure(std::uint64_t generation) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (generation != m_generation) return {GateTransitionStatus::StaleGeneration, m_generation};
        if (!m_stoppedFailurePending) return {GateTransitionStatus::AlreadyResolved, m_generation};
        m_stoppedFailurePending = false;
        m_terminalPending = false;
        return {GateTransitionStatus::Accepted, m_generation, ErrorCode::Stopped};
    }

    // Running -> WaitingForUser. Fails if a concurrent cancel already moved
    // the gate to Cancelling.
    GateTransitionResult tryPause(std::uint64_t generation) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (generation != m_generation) return {GateTransitionStatus::StaleGeneration, m_generation};
        if (m_state != AgentExecutionState::Running) return {GateTransitionStatus::InvalidState, m_generation};
        m_state = AgentExecutionState::WaitingForUser;
        return {GateTransitionStatus::Accepted, m_generation};
    }

    // Stop the gate. Returns a StopAdmission describing whether this call was
    // the one that performed the stop and whether an active turn was
    // interrupted (in which case a stopped-failure token is minted).
    StopAdmission stopWithAdmission() {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_state == AgentExecutionState::Stopped) {
            return {false, false, m_generation};
        }
        bool active = (m_state == AgentExecutionState::Running ||
                       m_state == AgentExecutionState::WaitingForUser ||
                       m_state == AgentExecutionState::Cancelling);
        std::uint64_t gen = m_generation;
        m_state = AgentExecutionState::Stopped;
        m_cancelled = true;
        m_cancellationCode = ErrorCode::Stopped;
        if (active) m_stoppedFailurePending = true;
        return {true, active, gen};
    }

    // Restores Idle when an admitted submit could not be posted to the
    // executor, so the next submit is not reported as Busy.
    bool rollbackSubmit(std::uint64_t generation) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (generation != m_generation || m_state != AgentExecutionState::Running || !m_terminalPending) {
            return false;
        }
        m_state = AgentExecutionState::Idle;
        m_terminalPending = false;
        m_cancelled = false;
        return true;
    }

    // Restores WaitingForUser when an admitted resume could not be posted.
    bool rollbackResume(std::uint64_t generation) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (generation != m_generation || m_state != AgentExecutionState::Running) return false;
        m_state = AgentExecutionState::WaitingForUser;
        return true;
    }

    // Restores the pre-cancel state when an admitted cancel could not be
    // posted. `previousState` is the state captured in the CancelResult
    // Admission at admit time (Running or WaitingForUser).
    bool rollbackCancel(std::uint64_t generation, AgentExecutionState previousState) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (generation != m_generation || m_state != AgentExecutionState::Cancelling) return false;
        if (previousState != AgentExecutionState::Running &&
            previousState != AgentExecutionState::WaitingForUser) {
            return false;
        }
        m_state = previousState;
        // Deliberately do NOT clear m_cancelled/m_cancellationCode here: the
        // facade passes the admission's captured previousState and is
        // responsible for whether the cancel is truly abandoned. The gate
        // only restores the state pointer so a subsequent transition can
        // observe the pre-cancel state.
        return true;
    }

    // --- Queries -----------------------------------------------------------

    bool isCurrent(std::uint64_t generation) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return generation == m_generation;
    }

    bool isCancelled(std::uint64_t generation) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return generation == m_generation && m_cancelled;
    }

    ErrorCode cancellationCode(std::uint64_t generation) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return generation == m_generation ? m_cancellationCode : ErrorCode::Cancelled;
    }

    AgentExecutionState state() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_state;
    }

    std::uint64_t generation() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_generation;
    }

private:
    mutable std::mutex m_mutex;
    AgentExecutionState m_state = AgentExecutionState::Idle;
    std::uint64_t m_generation = 0;
    bool m_cancelled = false;
    ErrorCode m_cancellationCode = ErrorCode::Cancelled;
    // True once a terminal outcome is pending/owned for the current generation.
    bool m_terminalPending = false;
    // True when stop() created one stopped-failure token to consume.
    bool m_stoppedFailurePending = false;
};

}  // namespace agent_engine
