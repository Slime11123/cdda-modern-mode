#pragma once
#ifndef CATA_SRC_FP3D_VRM_PLAYBACK_H
#define CATA_SRC_FP3D_VRM_PLAYBACK_H

#include "fp3d_player_playback.h"
#include "fp3d_vrm_retarget.h"

namespace fp3d_vrm
{
using fp3d_player_model::directed_stride;
using fp3d_player_model::locomotion_input;
using fp3d_player_model::orient_stride;
using fp3d_player_model::playback_pose;
using fp3d_player_model::successful_step;

class player_playback : private fp3d_player_model::player_playback
{
    public:
        playback_pose update( std::uint64_t now, const locomotion_input &input,
                              const retargeted_animations &library, float stride_rate = 1.f ) {
            return fp3d_player_model::player_playback::update( now, input, library.clips, stride_rate );
        }
};
} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_PLAYBACK_H
