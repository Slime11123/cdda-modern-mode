#pragma once
#ifndef CATA_SRC_FP3D_FRAMEGEN_PRESENT_H
#define CATA_SRC_FP3D_FRAMEGEN_PRESENT_H

namespace fp3d_upscale
{
// A completed simulation frame may have a generated predecessor. Never
// overwrite its slot before the real frame has been queued for display.
class framegen_present_order
{
    public:
        enum class phase { normal, generated_pending, real_pending };
        void publish( bool has_generated ) {
            phase_ = has_generated ? phase::generated_pending : phase::normal;
            showing_generated_ = false;
        }

        bool begin( bool allow_generated, bool fence_signalled ) {
            showing_generated_ = allow_generated && fence_signalled &&
                                 phase_ == phase::generated_pending;
            if( !showing_generated_ && phase_ == phase::generated_pending ) {
                // Already showing the real image or transitioning to a UI.
                // A late generated image must never be shown behind it.
                phase_ = phase::real_pending;
            }
            return showing_generated_;
        }

        bool finish( bool displayed ) {
            const bool generated = showing_generated_;
            showing_generated_ = false;
            if( displayed ) {
                phase_ = generated ? phase::real_pending : phase::normal;
            } else if( phase_ == phase::generated_pending ) {
                phase_ = phase::real_pending;
            }
            return generated && displayed;
        }

        void clear() {
            publish( false );
        }

    private:
        phase phase_ = phase::normal;
        bool showing_generated_ = false;
};

// Keep the frame scheduler portable: the renderer still owns the swapchain.
// Require headroom for a real/generated pair and do not interpolate slow,
// discontinuous or first frames.
inline bool frame_feeds_generation( float base_ms, bool reset )
{
    return !reset && base_ms >= 4.f && base_ms <= 25.f;
}
} // namespace fp3d_upscale
#endif // CATA_SRC_FP3D_FRAMEGEN_PRESENT_H
