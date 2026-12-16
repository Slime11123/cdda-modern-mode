#pragma once
#ifndef CATA_SRC_REALTIME_ATTACK_PROGRESS_H
#define CATA_SRC_REALTIME_ATTACK_PROGRESS_H

#include <algorithm>
#include <chrono>
#include <optional>

namespace realtime
{

// UI only. The native attack gate still owns the deadline.
inline std::optional<float> attack_progress( std::chrono::milliseconds now,
        std::optional<std::chrono::milliseconds> started, std::chrono::milliseconds ready )
{
    if( !started || ready <= *started || now >= ready + std::chrono::milliseconds( 150 ) ) {
        return std::nullopt;
    }
    return std::clamp( static_cast<float>( ( now - *started ).count() ) /
                       static_cast<float>( ( ready - *started ).count() ), 0.f, 1.f );
}

} // namespace realtime
#endif // CATA_SRC_REALTIME_ATTACK_PROGRESS_H
