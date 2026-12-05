#pragma once
#ifndef CATA_SRC_FP3D_PLAYER_EXPRESSION_H
#define CATA_SRC_FP3D_PLAYER_EXPRESSION_H

#include <cstdint>
#include <optional>
#include <random>

namespace fp3d_player_model
{
enum class expression_semantic : unsigned {
    blink, blink_left, blink_right, hurt, sleep, death, look_left, look_right, look_up, look_down, count
};

class blink_clock
{
    public:
        explicit blink_clock( unsigned seed = 1 ) : rng_( seed ) {}

        float sample( std::uint64_t now, bool enabled, bool closed ) {
            if( closed || !enabled ) {
                next_.reset();
                second_ = false;
                return closed ? 1.f : 0.f;
            }
            if( !next_ ) {
                next_ = now + interval_( rng_ );
            }
            if( now < *next_ ) {
                return 0.f;
            }
            constexpr std::uint64_t close = 75;
            constexpr std::uint64_t hold = 40;
            constexpr std::uint64_t open = 105;
            const auto elapsed = now - *next_;
            if( elapsed < close ) {
                return ease( static_cast<float>( elapsed ) / close );
            }
            if( elapsed < close + hold ) {
                return 1.f;
            }
            if( elapsed < close + hold + open ) {
                return 1.f - ease( static_cast<float>( elapsed - close - hold ) / open );
            }
            if( !second_ && double_blink_( rng_ ) == 0 && elapsed < 350 ) {
                next_ = now + 115;
                second_ = true;
            } else {
                next_ = now + interval_( rng_ );
                second_ = false;
            }
            return 0.f;
        }

    private:
        static float ease( float value ) {
            return value * value * ( 3.f - 2.f * value );
        }

        std::minstd_rand rng_;
        std::uniform_int_distribution<unsigned> interval_{ 2000, 6000 };
        std::uniform_int_distribution<unsigned> double_blink_{ 0, 8 };
        std::optional<std::uint64_t> next_;
        bool second_ = false;
};
} // namespace fp3d_player_model

#endif // CATA_SRC_FP3D_PLAYER_EXPRESSION_H
