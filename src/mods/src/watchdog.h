#pragma once

#include <QJSEngine>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace quarry::mods {

// Interrupts a script that runs past its deadline. The thread exists only for the duration of one
// call (constructed before it, joined after it), so an idle mod costs no thread or timer.
class Watchdog
{
public:
    Watchdog(QJSEngine *engine, std::chrono::milliseconds limit)
        : m_thread([this, engine, limit] {
            std::unique_lock lock(m_mutex);
            if (!m_cv.wait_for(lock, limit, [this] { return m_done; })) {
                m_fired = true;
                engine->setInterrupted(true); // documented as callable from any thread
            }
        })
    { }

    ~Watchdog()
    {
        {
            const std::lock_guard lock(m_mutex);
            m_done = true;
        }
        m_cv.notify_one();
        m_thread.join();
    }

    Watchdog(const Watchdog &) = delete;
    Watchdog &operator=(const Watchdog &) = delete;

    // Meaningful once the guarded call has returned.
    [[nodiscard]] bool fired()
    {
        const std::lock_guard lock(m_mutex);
        return m_fired;
    }

private:
    std::mutex m_mutex;
    std::condition_variable m_cv;
    bool m_done = false;
    bool m_fired = false;
    std::thread m_thread; // last: starts after the members above exist
};

} // namespace quarry::mods
