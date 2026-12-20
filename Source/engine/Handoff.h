#pragma once

// Hands a value from the message thread to the audio thread without locks, and frees the old one on the message thread.
//   message thread: publish (value), then collect() from a timer until it has gone through
//   audio thread:   current() at the top of each block
#include <atomic>
#include <memory>

namespace mdaw
{
    template <typename T>
    class Handoff
    {
    public:
        ~Handoff() { delete pending.exchange (nullptr); delete retired.exchange (nullptr); delete active; }

        void publish (std::shared_ptr<T> v) { latest = std::move (v); waiting = true; collect(); }
        const std::shared_ptr<T>& published() const { return latest; }

        void collect()
        {
            delete retired.exchange (nullptr);
            if (waiting && pending.load() == nullptr && retired.load() == nullptr)
            {
                pending.store (new Box { latest });
                waiting = false;
            }
        }

        // audio thread
        T* current()
        {
            if (retired.load() == nullptr)
                if (auto* p = pending.exchange (nullptr)) { retired.store (active); active = p; }
            return active != nullptr ? active->value.get() : nullptr;
        }

    private:
        struct Box { std::shared_ptr<T> value; };
        std::shared_ptr<T> latest;
        Box* active = nullptr;
        std::atomic<Box*> pending { nullptr }, retired { nullptr };
        bool waiting = false;
    };
}
