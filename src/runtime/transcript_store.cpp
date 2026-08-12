#include "agent_engine/runtime/transcript_store.h"

#include <exception>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>

// Windows headers pull in min/max macros that clash with stdlib; guard against
// that and keep the include lean.
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>  // MoveFileExW, MultiByteToWideChar, MOVEFILE_*
#else
#include <cstdio>  // std::rename
#endif

namespace agent_engine {

namespace {

// Convert a UTF-8 std::string to a std::wstring using MultiByteToWideChar.
// Returns an empty wstring on failure (callers treat an empty wide path as a
// conversion failure).
std::wstring toWide(const std::string& utf8) {
    if (utf8.empty()) {
        return std::wstring();
    }
#ifdef _WIN32
    const int needed = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        return std::wstring();
    }
    std::wstring wide(static_cast<std::size_t>(needed), L'\0');
    const int written = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), &wide[0], needed);
    if (written != needed) {
        return std::wstring();
    }
    return wide;
#else
    // Non-Windows: keep the narrow string; std::rename takes char* on POSIX.
    return std::wstring(utf8.begin(), utf8.end());
#endif
}

// Atomically replace `dest` with the file at `temp`. Returns true on success.
// On failure the temp file may remain on disk (callers accept that).
bool atomicReplace(const std::string& temp, const std::string& dest) {
#ifdef _WIN32
    const std::wstring wTemp = toWide(temp);
    const std::wstring wDest = toWide(dest);
    if (wTemp.empty() || wDest.empty()) {
        return false;  // path conversion failed
    }
    return MoveFileExW(wTemp.c_str(), wDest.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    // POSIX rename() is atomic on the same filesystem and replaces the dest.
    return std::rename(temp.c_str(), dest.c_str()) == 0;
#endif
}

}  // namespace

TranscriptStore::TranscriptStore(std::string directory)
    : m_directory(std::move(directory)), m_worker([this] { run(); }) {}

TranscriptStore::~TranscriptStore() noexcept {
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        m_stopping = true;
    }
    m_queueCv.notify_all();
    if (m_worker.joinable()) m_worker.join();
}

Result<bool> TranscriptStore::enqueue(TranscriptSnapshot snapshot) {
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        if (m_stopping) {
            return Result<bool>::failure(AgentError{
                ErrorCode::Stopped, "transcript store is stopping"});
        }
        // Only the newest pending snapshot for a session is useful because the
        // destination file is a latest-state record. Coalesce queued snapshots
        // without touching an in-flight write.
        for (auto it = m_queue.rbegin(); it != m_queue.rend(); ++it) {
            if (it->sessionId == snapshot.sessionId) {
                *it = std::move(snapshot);
                m_queueCv.notify_one();
                return Result<bool>::success(true);
            }
        }
        m_queue.push_back(std::move(snapshot));
    }
    m_queueCv.notify_one();
    return Result<bool>::success(true);
}

void TranscriptStore::flush() noexcept {
    std::unique_lock<std::mutex> lock(m_queueMutex);
    m_drainedCv.wait(lock, [this] { return m_queue.empty() && !m_writing; });
}

void TranscriptStore::run() {
    for (;;) {
        TranscriptSnapshot snapshot;
        {
            std::unique_lock<std::mutex> lock(m_queueMutex);
            m_queueCv.wait(lock, [this] { return m_stopping || !m_queue.empty(); });
            if (m_stopping && m_queue.empty()) return;
            snapshot = std::move(m_queue.front());
            m_queue.pop_front();
            m_writing = true;
        }
        (void)write(snapshot);
        {
            std::lock_guard<std::mutex> lock(m_queueMutex);
            m_writing = false;
            if (m_queue.empty()) m_drainedCv.notify_all();
        }
    }
}

std::mutex& TranscriptStore::mutexFor(const std::string& sessionId) {
    std::lock_guard<std::mutex> guard(m_sessionsMutex);
    auto it = m_sessionMutexes.find(sessionId);
    if (it == m_sessionMutexes.end()) {
        // Lazily allocate a per-session mutex. The entry is NEVER erased, so
        // the returned reference stays stable for the process lifetime.
        auto owned = std::make_unique<std::mutex>();
        auto* raw = owned.get();
        m_sessionMutexes.emplace(sessionId, std::move(owned));
        return *raw;
    }
    return *it->second;
}

Result<bool> TranscriptStore::write(const TranscriptSnapshot& snapshot) {
    // Serialize first (may throw on bad json; catch below). Serialization does
    // not touch the filesystem, so a failure here leaves no temp file behind.
    std::string payload;
    try {
        nlohmann::json j;
        j["session_id"] = snapshot.sessionId;
        j["query_id"] = snapshot.queryId;
        j["timestamp"] = snapshot.timestamp;
        j["turn_count"] = snapshot.turnCount;
        // agent_engine::Message has to_json; a vector of them serializes
        // element-wise via nlohmann.
        j["messages"] = snapshot.messages;
        j["usage"] = {
            {"prompt", snapshot.promptTokens},
            {"completion", snapshot.completionTokens},
            {"total", snapshot.totalTokens},
        };
        j["compact_count"] = snapshot.compactCount;
        j["frc_cleared_count"] = snapshot.frcClearedCount;
        j["status"] = snapshot.status;
        j["metadata"] = snapshot.metadata;
        payload = j.dump(2);
    } catch (const std::exception& e) {
        return Result<bool>::failure(AgentError{
            ErrorCode::Transport,
            "failed to serialize transcript: " + std::string(e.what())});
    }

    // Paths: m_directory/<sessionId>.json and m_directory/<sessionId>.json.tmp.<queryId>
    const std::string base = m_directory.empty()
        ? (snapshot.sessionId + ".json")
        : (m_directory + "/" + snapshot.sessionId + ".json");
    const std::string temp = base + ".tmp." + snapshot.queryId;

    // Per-session serialization: different sessions write concurrently; the same
    // session is serialized so two concurrent writes for one session never
    // interleave temp-file / replace steps.
    std::mutex& sessionMutex = mutexFor(snapshot.sessionId);
    std::lock_guard<std::mutex> sessionLock(sessionMutex);

    // Write the temp file (binary). If open/write/flush fails, return a failure
    // and leave the (possibly absent or partial) temp file in place; a later
    // successful write overwrites the same temp path.
    try {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            return Result<bool>::failure(AgentError{
                ErrorCode::Transport,
                "failed to write transcript temp file (open failed): " + temp});
        }
        out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        if (!out) {
            return Result<bool>::failure(AgentError{
                ErrorCode::Transport,
                "failed to write transcript temp file (write failed): " + temp});
        }
        out.flush();
        if (!out) {
            return Result<bool>::failure(AgentError{
                ErrorCode::Transport,
                "failed to write transcript temp file (flush failed): " + temp});
        }
        out.close();
    } catch (const std::exception& e) {
        return Result<bool>::failure(AgentError{
            ErrorCode::Transport,
            "failed to write transcript temp file: " + std::string(e.what())});
    }

    // Atomic replace: temp -> base. Do NOT delete the destination first. A
    // failure here leaves the temp file on disk (acceptable; a later write
    // reuses the same temp path).
    if (!atomicReplace(temp, base)) {
        return Result<bool>::failure(AgentError{
            ErrorCode::Transport,
            "failed to atomically replace transcript file: " + base});
    }

    return Result<bool>::success(true);
}

}  // namespace agent_engine
