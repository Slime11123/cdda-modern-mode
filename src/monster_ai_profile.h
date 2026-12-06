#pragma once
#include <chrono>

namespace monster_ai_profile
{
struct sample {
    unsigned calls = 0;
    double milliseconds = 0;
};
struct statistics {
    sample targets;
    sample route;
    sample straight_fallback;
    sample zone_rebuild;
};
// Only the isolated benchmark supplies a counter; regular gameplay does no clock reads.
inline thread_local statistics *capture = nullptr;

class scope
{
    using clock = std::chrono::steady_clock;
    sample *target = nullptr;
    clock::time_point start;
    public:
        explicit scope( sample statistics::*member )
        {
            if( capture ) {
                target = &( capture->*member );
                start = clock::now();
            }
        }
        ~scope() {
            stop();
        }
        scope( const scope & ) = delete;
        scope &operator=( const scope & ) = delete;

        void stop() {
            if( target ) {
                ++target->calls;
                target->milliseconds += std::chrono::duration<double, std::milli>(
                                            clock::now() - start ).count();
                target = nullptr;
            }
        }
};
} // namespace monster_ai_profile
