#pragma once
#ifndef CATA_SRC_FP3D_ATTACK_JOINTS_H
#define CATA_SRC_FP3D_ATTACK_JOINTS_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>

#include "realtime_monster_attack.h"

namespace fp3d_creature_attack
{
enum class anatomy : uint8_t {
    arm, pair, raised, low, grip, paw, jaw, fang, horn, beak, pincer, sting, vine, wing, core, tool, kick, rush
};

// One record per native foreground silhouette. The two contacts may be a
// pair of hands, muzzle and paw, two mandibles, or a stinger and wing.
struct landmarks {
    uint32_t signature;
    anatomy form;
    bool left;
    uint8_t x, y, second_x, second_y, pivot_x, pivot_y, face_x, face_y, hip;
};

inline constexpr landmarks attack_joints[] = {
#include "fp3d_attack_joints.inc"
};

inline const landmarks *find_joints( uint32_t signature )
{
    const auto it = std::lower_bound( std::begin( attack_joints ), std::end( attack_joints ),
    signature, []( const landmarks &a, uint32_t b ) {
        return a.signature < b;
    } );
    return it != std::end( attack_joints ) && it->signature == signature ? it : nullptr;
}

// Pixel-space translations for the chest and the two distal pieces. A hand
// moves as a unit through its fingertips. Only the elbow takes up the bend.
struct strike {
    struct shift {
        float x, y;
    };
    const landmarks &j;
    const float w, h;
    float tx, ty, sx, sy, px, py;
    float radius, length, support;
    shift trunk{}, end{}, other{};
    bool both = false;
    bool mouth = false;
    bool airborne = false;
    bool solid = false;
    bool paws = false;
    float opening = 0;

    strike( const landmarks &joints, int width, int height, int style, float load, float hit,
            float snap ) : j( joints ), w( width ), h( height ),
        tx( j.x / 255.f ), ty( j.y / 255.f ), sx( j.second_x / 255.f ), sy( j.second_y / 255.f ),
        px( j.pivot_x / 255.f ), py( j.pivot_y / 255.f ) {
        namespace attack = realtime::monster_attack;
        const anatomy k = j.form;
        const bool hands = k == anatomy::arm || k == anatomy::pair || k == anatomy::raised ||
                           k == anatomy::low || k == anatomy::grip;
        // A special attack always wins. A generic lunge may also be a
        // dinosaur biting, a tendril reaching, or a tool striking.
        if( style == attack::lunge || style == attack::smash ||
            ( style == attack::surge && ( hands || k == anatomy::fang || k == anatomy::jaw ) ) ) {
            if( hands ) {
                style = attack::smash;
            } else if( k == anatomy::jaw || k == anatomy::fang ) {
                style = attack::bite;
            } else if( k == anatomy::vine ) {
                style = attack::lash;
            } else if( k == anatomy::core ) {
                style = attack::surge;
            } else if( k == anatomy::tool ) {
                style = attack::mechanical;
            }
        }
        const float swing = .68f * snap + .32f * hit;
        const float reach = hit - .55f * load;
        const float step = std::clamp( .11f * w, 1.4f, std::max( 2.f, h * .21f ) );
        const float rise = std::max( 1.f, h * .075f );
        const float span = std::max( 1.f, std::hypot( ( tx - px ) * w, ( ty - py ) * h ) );
        const float arc = std::clamp( span * .56f, rise * 1.15f, rise * 2.8f );
        support = std::clamp( j.hip / 255.f, .56f, .74f );
        radius = std::max( 1.15f, std::min( w, h ) * .13f );
        length = std::max( radius + 1, std::min( span * .85f, h * .35f + radius ) );
        trunk = { step * reach, rise * ( .72f * hit - .46f * load ) };
        switch( style ) {
            case attack::smash:
            case attack::grab:
            case attack::rake: {
                both = true;
                if( !hands && ( k == anatomy::paw || k == anatomy::jaw || k == anatomy::horn ) ) {
                    // The attacking paw, not the snout, leads a quadruped's swipe.
                    paws = true;
                    end = { step * reach, rise * ( hit - .65f * load ) };
                    other = { step * ( 1.85f * swing - .55f * load ), -rise * ( 2 * load + .5f * swing ) };
                    break;
                }
                if( style == attack::grab ) {
                    end = { step * ( 2.1f * swing - .8f * load ), -rise * ( .62f * swing + load ) };
                    other = { step * ( 1.6f * swing - .3f * load ), rise * ( .38f * hit - .8f * load ) };
                } else if( style == attack::rake ) {
                    end = { step * ( 1.73f * swing - .72f * load ), arc * ( .48f * swing - .85f * load ) };
                    other = { step * ( 1.35f * swing - .48f * load ), arc * ( .82f * hit - .45f * load ) };
                } else {
                    const float wind = k == anatomy::raised ? .32f : k == anatomy::grip ? .76f :
                                       ty > .60f ? .88f : 1.12f;
                    const float fall = k == anatomy::raised ? 1.8f : k == anatomy::low ? .39f : .68f;
                    end = { step * ( .98f * hit - .52f * load ), arc * ( fall * swing - wind * load ) };
                    other = { step * ( 1.23f * swing + .22f * load ), arc * ( .54f * hit - .72f * load ) };
                    if( k == anatomy::grip ) {
                        other = { end.x, .6f * end.y };
                    } else if( sx > .68f && std::abs( sy - ty ) < .3f ) {
                        // Side-by-side hands on a double reach keep the gap between them.
                        other = { end.x - .21f * step * swing, end.y };
                    } else if( sy < .26f ) {
                        other = { step * ( .94f * hit - .27f * load ), arc * ( 1.28f * swing - .37f * load ) };
                    }
                }
                break;
            }
            case attack::bite:
            case attack::peck:
            case attack::ram: {
                const bool peck = style == attack::peck;
                const bool ram = style == attack::ram;
                mouth = true;
                tx = j.face_x / 255.f;
                ty = j.face_y / 255.f;
                radius = std::max( radius, std::min( .18f * w, .23f * h ) );
                length = std::max( radius + 1, std::hypot( ( tx - px ) * w, ( ty - py ) * h ) + radius );
                end = { step * ( ( ram ? 1.76f : 1.94f ) * swing - .91f * load ),
                        rise * ( ( peck ? 2.48f : 1.1f ) * swing + ( ram ? 1.35f : -1.22f ) * load ) };
                if( k == anatomy::fang ) {
                    // A biting mutant can still have a separate reaching claw.
                    both = true;
                    other = { step * ( 1.25f * swing - .75f * load ), rise * ( .78f * hit - load ) };
                }
                if( !ram && h >= 6 && w >= 6 ) {
                    opening = std::clamp( .075f * h, 1.f, 3.f ) * ( load + .18f * ( hit - snap ) );
                }
                break;
            }
            case attack::kick:
                paws = true;
                tx = sx;
                ty = sy;
                if( k == anatomy::kick ) {
                    tx = j.x / 255.f;
                    ty = j.y / 255.f;
                }
                trunk = { -.45f * step * reach, -.36f * rise * hit };
                end = { step * ( 2.18f * swing - .84f * load ), -rise * ( 2.1f * swing + 1.4f * load ) };
                break;
            case attack::pounce:
            case attack::dive:
            case attack::sting: {
                const bool dive = style == attack::dive;
                const bool sting = style == attack::sting;
                airborne = both = paws = true;
                trunk = { step * ( 1.65f * hit - .61f * load ),
                          rise * ( dive ? 1.3f * swing - 2 * load : sting ? reach : -.92f * swing + .9f * load ) };
                end = { trunk.x + step * ( sting ? 1.42f : .49f ) * swing,
                        trunk.y + rise * ( sting ? 1.34f * swing - load : -.6f * load ) };
                other = { trunk.x + step * ( dive || sting ? -.45f : 1.04f ) * swing,
                          trunk.y + rise * ( dive || sting ? -1.35f * swing + load : -.78f * swing - .55f * load ) };
                break;
            }
            case attack::clamp:
                both = true;
                end = { step * ( 1.62f * swing - .4f * load ), rise * ( .76f * snap - 1.24f * load ) };
                other = { step * ( 1.26f * swing - .8f * load ), rise * ( 1.12f * load - .62f * snap ) };
                break;
            case attack::lash:
                both = true;
                trunk = { .44f * step * reach, .46f * rise * hit };
                end = { 2.18f * step * reach, rise * ( 1.61f * swing - 1.7f * load ) };
                other = { 1.4f * step * reach, rise * ( 1.13f * load - .74f * swing ) };
                break;
            case attack::surge:
                both = true;
                trunk = { step * .54f * reach, rise * ( 1.45f * load - 1.4f * swing ) };
                end = { step * ( 1.97f * hit - .93f * load ), trunk.y * .43f };
                other = { step * ( -.63f * hit + .56f * load ), trunk.y };
                break;
            case attack::mechanical:
            case attack::thrust:
                solid = true;
                trunk = { .72f * step * reach, 0 };
                end = { step * ( ( style == attack::thrust ? 2.5f : 1.72f ) * swing - .9f * load ),
                        style == attack::thrust ? -.72f * rise * swing : 0.f };
                break;
            default:
                end = { 1.72f * step * reach, rise * ( load - swing ) };
                break;
        }
    }

    shift at( float x, float y ) const {
        const float u = j.left ? 1 - x : x;
        const auto fade = []( float t ) {
            t = std::clamp( t, 0.f, 1.f );
            return t * t * ( 3 - 2 * t );
        };
        const float upper = airborne || h < 4 ? 1.f : fade( ( support - y ) / .29f );
        const auto weight = [&]( float cx, float cy ) {
            const float dx = ( u - cx ) * w;
            const float dy = ( y - cy ) * h;
            const float dist = std::sqrt( dx * dx + dy * dy );
            const float round = 1 - fade( ( dist - radius ) / std::max( 1.f, length - radius ) );
            // Extend the grip all the way out to the end of a weapon, claw
            // or muzzle. The boundary follows the line from pivot to tip.
            const float vx = ( cx - px ) * w, vy = ( cy - py ) * h;
            const float len = std::max( 1.f, std::sqrt( vx * vx + vy * vy ) );
            const float cross = std::abs( dx * vy - dy * vx ) / len;
            const float axial = ( dx * vx + dy * vy ) / len;
            const float shaft = ( 1 - fade( ( cross - radius ) / ( radius + 1 ) ) ) *
                                fade( ( axial + len ) / std::max( 1.f, .78f * len ) );
            float power = std::max( round, shaft );
            if( !airborne ) {
                if( cy < .8f ) {
                    power *= 1 - fade( ( y - std::max( support - .05f, cy + .082f ) ) / .105f );
                }
                if( !paws && h >= 7 ) {
                    // Keep the soles and contact shadow in place, including
                    // low slung creatures resting on their forearms.
                    power *= 1 - fade( ( y - .825f ) / .10f );
                }
            }
            return power;
        };
        const float main = weight( tx, ty );
        const float second = both ? weight( sx, sy ) : 0;
        const float strength = std::max( main, second );
        const bool secondary = second > main || ( second == main && both &&
                               std::abs( u - sx ) + std::abs( y - sy ) <
                               std::abs( u - tx ) + std::abs( y - ty ) );
        const shift tip = secondary ? other : end;
        const float body = upper * ( 1 - strength );
        shift delta{ trunk.x * body + tip.x * strength, trunk.y * body + tip.y * strength };
        if( mouth && opening > 0 && u > tx - .19f ) {
            // Keep the jaw hinge closed while the lips part on windup.
            const float jaw = fade( ( u - tx + .19f ) / .16f ) * main;
            delta.y += ( y > ty ? .73f : -.34f ) * opening * jaw;
        }
        if( solid && main > .68f ) {
            delta = end;
        }
        if( j.left ) {
            delta.x = -delta.x;
        }
        return delta;
    }
};
} // namespace fp3d_creature_attack
#endif
