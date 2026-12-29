#pragma once

#include <deque>
#include <string>
#include <utility>

namespace realtime
{
// A notification raised by an event subscriber must not pump input or advance
// the world again until all subscribers and the current frame have finished.
class notification_queue
{
    public:
        notification_queue() : previous( active ) {
            active = this;
        }
        ~notification_queue() {
            active = previous;
        }
        notification_queue( const notification_queue & ) = delete;
        notification_queue &operator=( const notification_queue & ) = delete;

        struct notice {
            std::string text;
            bool dialogue;
        };

        static bool defer( const std::string &message, bool dialogue = false ) {
            if( !active ) {
                return false;
            }
            active->messages.push_back( { message, dialogue } );
            return true;
        }

        bool empty() const {
            return messages.empty();
        }

        notice pop() {
            auto message = std::move( messages.front() );
            messages.pop_front();
            return message;
        }

    private:
        inline static thread_local notification_queue *active = nullptr;
        notification_queue *previous;
        std::deque<notice> messages;
};
} // namespace realtime
