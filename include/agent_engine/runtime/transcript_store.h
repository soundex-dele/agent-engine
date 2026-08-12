#ifndef AGENT_WORKFLOW_RUNTIME_TRANSCRIPT_STORE_H
#define AGENT_WORKFLOW_RUNTIME_TRANSCRIPT_STORE_H

#include <cstdint>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include <thread>

#include <nlohmann/json.hpp>

#include "agent_engine/core/types.h"  // agent_engine::Message
#include "agent_engine/protocol/result.h"  // Result, AgentError, ErrorCode

namespace agent_engine {

// ============================================================================
// TranscriptSnapshot
// ============================================================================
//
// An immutable snapshot of the workflow's conversation transcript at a point in
// time, to be persisted atomically by TranscriptStore. The `timestamp` is an
// ISO-8601 string provided by the CALLER (the store does NOT call any time
// functions, to preserve determinism in tests). The `messages` vector uses the
// canonical agent_engine::Message representation; it is copied into the
// snapshot at capture time so later mutations of the live history do not affect
// the persisted record.
struct TranscriptSnapshot {
    std::string sessionId;
    std::string queryId;
    std::string timestamp;          // ISO-8601 string (caller-provided)
    int turnCount = 0;
    std::vector<agent_engine::Message> messages;

    // usage / compact / FRC / status
    int promptTokens = 0;
    int completionTokens = 0;
    int totalTokens = 0;
    int compactCount = 0;       // number of compactions applied
    int frcClearedCount = 0;    // number of tool results cleared
    std::string status;         // "running" | "completed" | "failed" | "cancelled"
    nlohmann::json metadata;    // catch-all
};

// ============================================================================
// TranscriptStore
// ============================================================================
//
// Writes TranscriptSnapshots to disk atomically. Each write:
//   1. Serializes the snapshot to pretty JSON.
//   2. Writes the JSON to a temp file named `<sessionId>.json.tmp.<queryId>`.
//   3. Flushes and closes the temp file.
//   4. Atomically replaces the destination `<sessionId>.json` with the temp
//      file (MoveFileExW on Windows with MOVEFILE_REPLACE_EXISTING |
//      MOVEFILE_WRITE_THROUGH; std::rename on POSIX).
//
// On any failure write() returns Result<bool>::failure(AgentError{...}) and
// NEVER throws — filesystem errors are caught and translated. A failed atomic
// replace may leave a stale temp file behind; that is acceptable (a later
// successful write overwrites it via the same temp path).
//
// Concurrency: writes for DIFFERENT sessions proceed concurrently; writes for
// the SAME session are serialized via a lazily-allocated per-session mutex.
// Per-session mutexes are NEVER erased, so references returned by mutexFor()
// remain stable for the process lifetime.
class TranscriptStore {
public:
    explicit TranscriptStore(std::string directory);
    ~TranscriptStore() noexcept;

    TranscriptStore(const TranscriptStore&) = delete;
    TranscriptStore& operator=(const TranscriptStore&) = delete;

    // Write a snapshot atomically. Returns success(true) on success, failure
    // (ErrorCode::Transport) on a write/replace error. Never throws.
    Result<bool> write(const TranscriptSnapshot& snapshot);

    // Enqueue a snapshot for background serialization and atomic persistence.
    // The worker drains accepted snapshots before destruction.
    Result<bool> enqueue(TranscriptSnapshot snapshot);
    void flush() noexcept;

private:
    // Lazily allocate (under m_sessionsMutex) and return a reference to the
    // per-session mutex. The reference is stable for process lifetime.
    std::mutex& mutexFor(const std::string& sessionId);
    void run();

    std::string m_directory;
    std::mutex m_sessionsMutex;
    std::unordered_map<std::string, std::unique_ptr<std::mutex>> m_sessionMutexes;
    std::mutex m_queueMutex;
    std::condition_variable m_queueCv;
    std::condition_variable m_drainedCv;
    std::deque<TranscriptSnapshot> m_queue;
    bool m_stopping = false;
    bool m_writing = false;
    std::thread m_worker;
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_RUNTIME_TRANSCRIPT_STORE_H
