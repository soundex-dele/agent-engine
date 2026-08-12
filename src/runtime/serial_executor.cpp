#include "agent_engine/runtime/serial_executor.h"

#include <utility>

namespace agent_engine {

SerialExecutor::SerialExecutor() : m_worker([this] { run(); }) {
    m_workerId = m_worker.get_id();
}

SerialExecutor::~SerialExecutor() noexcept {
    stop();
}

bool SerialExecutor::post(std::function<void()> task) {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_stopping) {
            return false;
        }
        m_tasks.push(std::move(task));
    }
    m_cv.notify_one();
    return true;
}

void SerialExecutor::stop() noexcept {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_stopping) {
            return;  // idempotent
        }
        m_stopping = true;
    }
    m_cv.notify_all();

    // If stop() is being called from within the worker thread itself, do not
    // join() — that would deadlock. The worker will see m_stopping is set, run
    // the current task to completion, then exit its loop.
    if (std::this_thread::get_id() == m_workerId) {
        return;
    }

    if (m_worker.joinable()) {
        m_worker.join();
    }
}

void SerialExecutor::run() {
    std::unique_lock<std::mutex> lock(m_mutex);
    for (;;) {
        m_cv.wait(lock, [&] { return m_stopping || !m_tasks.empty(); });
        if (m_stopping && m_tasks.empty()) {
            return;
        }
        auto task = std::move(m_tasks.front());
        m_tasks.pop();
        lock.unlock();
        task();
        lock.lock();
    }
}

}  // namespace agent_engine
