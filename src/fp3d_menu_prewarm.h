#pragma once
#ifndef CATA_SRC_FP3D_MENU_PREWARM_H
#define CATA_SRC_FP3D_MENU_PREWARM_H

namespace fp3d_menu
{
// Only normal launches targeting the title should prewarm the sandbox.
inline bool prewarm_requested = false;
}

#endif
