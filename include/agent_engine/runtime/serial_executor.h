#ifndef AGENT_WORKFLOW_RUNTIME_SERIAL_EXECUTOR_H
#define AGENT_WORKFLOW_RUNTIME_SERIAL_EXECUTOR_H

#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <queue>
#include <thread>

namespace agent_engine {

// ============================================================================
// SerialExecutor
// ============================================================================
//
// A single-worker FIFO task executor. Tasks posted via post() are run in
// submission order on one dedicated worker thread, so work queued before a
// given task is guaranteed to have completed (with release semantics) before
// that task begins.
//
// Lifecycle:
//   - The worker thread is started in the constructor.
//   - post(task) enqueues a task and notifies the worker. It returns false once
//     stop() has been called (i.e. after m_stopping is true new posts are
//     rejected). post() is the only public enqueue and is callable from any
//     thread.
//   - stop() is idempotent. It sets the stopping flag, drains already-accepted
//     tasks (the worker runs them to completion), then joins the worker thread
//     — UNLESS stop() is called from within the worker thread itself, in which
//     case it sets stopping and returns without joining (joining would
//     deadlock). The worker then finishes the current task and exits.
//   - The destructor calls stop() (noexcept).
//
// Detecting "called from the worker thread" is done by storing the worker
// thread's id (m_workerId) and comparing against std::this_thread::get_id().
class SerialExecutor {
public:
    // Starts the worker thread immediately so the first post() can be served
    // without latency.
    SerialExecutor();

    // Calls stop() (noexcept) to drain and join the worker.
    ~SerialExecutor() noexcept;

    SerialExecutor(const SerialExecutor&) = delete;
    SerialExecutor& operator=(const SerialExecutor&) = delete;
    SerialExecutor(SerialExecutor&&) = delete;
    SerialExecutor& operator=(SerialExecutor&&) = delete;

    // Enqueue a task for serial execution. Returns false once stop() has begun
    // (m_stopping is true); returns true when the task was accepted.
    bool post(std::function<void()> task);

    // Stop accepting new tasks and join the worker. Idempotent. Safe to call
    // from within a running task (in that case the join is skipped to avoid
    // self-deadlock; the worker finishes the current task and then exits).
    void stop() noexcept;

private:
    // Worker loop: wait for tasks or the stopping flag, run accepted tasks in
    // FIFO order, and return once stopped and drained.
    void run();

    std::mutex m_mutex;
    std::condition_variable m_cv;
    std::queue<std::function<void()>> m_tasks;
    bool m_stopping = false;
    std::thread m_worker;
    std::thread::id m_workerId;  // id of the worker thread; used to detect
                                // stop()-from-within-worker.
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_RUNTIME_SERIAL_EXECUTOR_H
