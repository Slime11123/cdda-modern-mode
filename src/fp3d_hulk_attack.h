#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <vector>

#include "fp3d_ultica_walk.h"
#include "realtime_monster_attack.h"

namespace fp3d_hulk_attack
{
// Joint centres in native pixels. The short sprites start with open hands
// below the chest. The tall sprite already has both fists above the skull.
struct pixel {
    int x, y;
    pixel operator+( pixel p ) const {
        return { x + p.x, y + p.y };
    }
};

struct pose {
    int tick;
    pixel lean, elbow, fist, rear_elbow, rear_fist;
};

inline constexpr pose relaxed{ 0, {0,0}, {14,53}, {27,61}, {45,54}, {56,53} };
inline constexpr pose raised{ 0, {0,0}, {12,29}, {15,21}, {43,20}, {31,20} };
inline constexpr pose raising{ 46, {-1,0}, {9,30}, {10,16}, {46,21}, {34,16} };
inline constexpr pose end_pose( pose start )
{
    start.tick = 49;
    return start;
}

inline constexpr pose low[] = {
    relaxed,
    {  5, {-1, 2}, {12,51}, {26,56}, {47,54}, {60,48} },
    {  9, {-2, 0}, { 9,39}, {18,26}, {54,39}, {62,27} },
    { 14, {-3,-3}, {11,23}, {23,13}, {49,26}, {45,12} },
    { 16, {-3,-3}, {11,23}, {23,13}, {49,26}, {45,12} },
    { 17, { 0,-2}, {23,22}, {38,15}, {56,29}, {60,15} },
    { 18, { 3, 0}, {36,28}, {51,25}, {59,35}, {71,31} },
    { 19, { 5, 4}, {41,45}, {56,50}, {63,50}, {76,54} },
    { 20, { 7, 8}, {36,61}, {48,70}, {58,61}, {71,66} },
    { 23, { 7, 8}, {36,61}, {48,70}, {58,61}, {71,66} },
    { 26, { 6, 6}, {36,57}, {49,64}, {58,58}, {71,61} },
    { 30, { 5, 7}, {34,59}, {46,68}, {56,60}, {69,64} },
    { 37, { 3, 4}, {25,58}, {39,65}, {52,58}, {65,60} },
    { 45, { 0, 1}, {16,54}, {29,62}, {46,55}, {58,55} },
    end_pose( relaxed )
};
inline constexpr pose high[] = {
    raised,
    {  6, {-1, 2}, {10,32}, {12,19}, {45,24}, {32,21} },
    { 14, {-4,-4}, { 5,24}, {10,10}, {38,14}, {26, 7} },
    { 16, {-4,-4}, { 5,24}, {10,10}, {38,14}, {26, 7} },
    { 17, { 0,-3}, {18,20}, {30,10}, {48,18}, {48, 5} },
    { 18, { 4, 0}, {35,24}, {49,21}, {55,29}, {67,26} },
    { 19, { 7, 5}, {45,42}, {60,46}, {61,44}, {75,48} },
    { 20, { 8,10}, {39,62}, {50,74}, {57,54}, {69,64} },
    { 23, { 8,10}, {39,62}, {50,74}, {57,54}, {69,64} },
    { 26, { 7, 8}, {39,58}, {51,68}, {57,51}, {69,60} },
    { 30, { 6, 9}, {37,60}, {48,72}, {55,53}, {67,63} },
    { 36, { 4, 5}, {28,58}, {40,62}, {54,45}, {67,47} },
    { 41, { 1, 2}, {12,51}, {17,37}, {52,32}, {61,19} },
    raising, end_pose( raised )
};

// A rake crosses the chest with the near hand. A grab extends both
// hands, then draws them into the ribs. Biting leaves the head clear.
inline constexpr pose scratch[] = {
    relaxed,
    {  9, {-2, 1}, {10,43}, {19,31}, {42,55}, {54,59} },
    { 15, {-3,-1}, {10,29}, {24,22}, {41,53}, {53,60} },
    { 18, { 1, 0}, {26,23}, {41,20}, {45,54}, {57,61} },
    { 20, { 7, 1}, {43,47}, {58,50}, {50,56}, {61,61} },
    { 24, { 7, 5}, {40,56}, {54,63}, {55,54}, {68,54} },
    { 32, { 3, 4}, {26,57}, {41,63}, {51,55}, {64,56} },
    end_pose( relaxed )
};
inline constexpr pose clutch[] = {
    relaxed,
    { 14, {-3, 2}, {13,54}, {27,51}, {42,57}, {56,52} },
    { 20, { 7, 1}, {42,49}, {57,51}, {61,40}, {75,37} },
    { 26, { 7, 1}, {42,49}, {57,51}, {61,40}, {75,37} },
    { 35, {-2, 0}, {21,53}, {35,50}, {46,54}, {59,47} },
    end_pose( relaxed )
};
inline constexpr pose gnaw[] = {
    relaxed,
    { 15, {-4,-2}, { 7,45}, {18,54}, {44,51}, {56,57} },
    { 20, { 9, 5}, {20,55}, {32,65}, {54,60}, {66,64} },
    { 24, { 9, 5}, {20,55}, {32,65}, {54,60}, {66,64} },
    { 32, { 4, 1}, {15,50}, {25,61}, {48,55}, {60,60} },
    end_pose( relaxed )
};
inline constexpr pose scratch_high[] = {
    raised,
    { 15, {-3,-1}, { 6,30}, { 9,16}, {48,29}, {58,20} },
    { 18, { 2, 0}, {26,24}, {40,17}, {54,36}, {64,27} },
    { 20, { 7, 2}, {45,43}, {60,44}, {57,31}, {64,18} },
    { 25, { 7, 7}, {35,60}, {50,66}, {58,35}, {66,23} },
    { 34, { 2, 4}, {13,54}, {23,43}, {54,32}, {56,18} },
    raising, end_pose( raised )
};
inline constexpr pose clutch_high[] = {
    raised,
    { 14, {-2, 2}, { 8,36}, {13,23}, {50,28}, {59,16} },
    { 20, { 7, 4}, {44,51}, {58,48}, {60,36}, {74,32} },
    { 26, { 7, 4}, {44,51}, {58,48}, {60,36}, {74,32} },
    { 35, {-1, 2}, {22,56}, {36,50}, {52,38}, {62,29} },
    raising, end_pose( raised )
};
inline constexpr pose gnaw_high[] = {
    raised,
    { 15, {-3, 0}, { 5,39}, { 8,25}, {50,41}, {60,51} },
    { 20, { 9, 8}, {16,54}, {19,68}, {58,54}, {68,65} },
    { 24, { 9, 8}, {16,54}, {19,68}, {58,54}, {68,65} },
    { 32, { 3, 3}, {10,49}, { 8,62}, {52,46}, {65,50} },
    { 41, { 0, 0}, { 8,35}, { 4,21}, {53,23}, {49,11} },
    end_pose( raised )
};

template<size_t N>
inline pose interpolate( const pose ( &keys )[N], int tick )
{
    pose a = keys[0];
    for( const auto &b : keys ) {
        if( tick < b.tick ) {
            const float f = float( tick - a.tick ) / ( b.tick - a.tick );
            const auto mix = [f]( pixel p, pixel q ) -> pixel {
                return { p.x + int( std::round( f * ( q.x - p.x ) ) ),
                         p.y + int( std::round( f * ( q.y - p.y ) ) ) };
            };
            return { tick, mix( a.lean, b.lean ), mix( a.elbow, b.elbow ), mix( a.fist, b.fist ),
                     mix( a.rear_elbow, b.rear_elbow ), mix( a.rear_fist, b.rear_fist ) };
        }
        a = b;
    }
    return a;
}

inline pose sample( bool tall, int tick, int style = realtime::monster_attack::smash )
{
    using namespace realtime::monster_attack;
    switch( style ) {
        case bite:
            return tall ? interpolate( gnaw_high, tick ) : interpolate( gnaw, tick );
        case rake:
            return tall ? interpolate( scratch_high, tick ) : interpolate( scratch, tick );
        case realtime::monster_attack::grab:
            return tall ? interpolate( clutch_high, tick ) : interpolate( clutch, tick );
        default:
            return tall ? interpolate( high, tick ) : interpolate( low, tick );
    }
}

// Each run either copies a row of the original art or paints with one
// palette sample from that same skin, retaining light and status tints.
struct run {
    int x, y, length, u, v;
    bool solid;
};
using drawing = std::vector<run>;
using palette = std::array<pixel, 4>;

// A cut follows the edge of a limb in the original foreground. Both ends
// are inclusive. Interpolate the intervening scanlines on the pixel grid.
struct cut {
    int y, left, right;
};
using mask = std::initializer_list<cut>;

struct arm_pixels {
    static constexpr int width = 96, height = 104, border = 8;
    std::array<unsigned short, width * height> source = {};

    // Work backwards from the output pixel centres so an elbow never
    // develops pinholes when a diagonal crosses an integer coordinate.
    void place( mask shape, pixel from, pixel to, pixel a, pixel b, bool curl = false ) {
        const int dx = b.x - a.x, dy = b.y - a.y;
        const int sx = to.x - from.x, sy = to.y - from.y;
        const float size = std::max( 1, dx * dx + dy * dy );
        const float cross_scale = ( curl ? .86f : 1.f ) / std::sqrt( size * ( sx * sx + sy * sy ) );
        std::array<int, 96> lo = {}, hi = {};
        cut previous = *shape.begin();
        for( const cut &edge : shape ) {
            for( int y = previous.y; y <= edge.y; ++y ) {
                const float f = float( y - previous.y ) / std::max( 1, edge.y - previous.y );
                lo[y] = std::lround( previous.left + f * ( edge.left - previous.left ) );
                hi[y] = std::lround( previous.right + f * ( edge.right - previous.right ) );
            }
            previous = edge;
        }
        const int top = shape.begin()->y, bottom = previous.y;
        for( int y = std::max( -border, std::min( a.y, b.y ) - 13 );
             y <= std::min( height - border - 1, std::max( a.y, b.y ) + 13 ); ++y ) {
            for( int x = std::max( -border, std::min( a.x, b.x ) - 13 );
                 x <= std::min( width - border - 1, std::max( a.x, b.x ) + 13 ); ++x ) {
                const float along = ( ( x - a.x ) * dx + ( y - a.y ) * dy ) / size;
                const float across = ( ( y - a.y ) * dx - ( x - a.x ) * dy ) * cross_scale;
                const int u = std::lround( from.x + along * sx - across * sy );
                const int v = std::lround( from.y + along * sy + across * sx );
                if( v < top || v > bottom || u < lo[v] || u > hi[v] ) {
                    continue;
                }
                // Curl the fingertips in towards the palm at the wrist.
                if( curl && ( along > 1.07f || ( along > .90f && std::abs( across ) > .23f ) ) ) {
                    continue;
                }
                source[( y + border ) * width + x + border] = 1 + v * 64 + u;
            }
        }
    }

    // Fold the four fingertips across the palm. Sample the skin at the
    // thumb, wrist and finger joints, preserving the rest of the hand.
    void clench( pixel hand, pixel elbow, bool rear, bool chibi ) {
        // Knuckle highlights alternate with the gaps between the fingers.
        // Orient the thumb along the forearm on the way down.
        static constexpr const char *fold[] = {
            "  34343  ", " 4343432 ", "343232321", "232121211",
            "122322211", " 1133321 ", "  21121  ", "   11    "
        };
        const palette colors = chibi ? palette{{ {20,46}, {22,32}, {12,46}, {20,30} }} :
                               palette{{ {39,37}, {25,62}, {26,60}, {27,58} }};
        const bool down = hand.y > elbow.y;
        for( int j = 0; j < 8; ++j ) {
            for( int i = 0; i < 9; ++i ) {
                if( fold[j][i] == ' ' ) {
                    continue;
                }
                const int a = rear ? i - 4 : 4 - i;
                const int x = hand.x + border + ( down ? a : 3 - j );
                const int y = hand.y + border + ( down ? 3 - j : a );
                const pixel p = colors[fold[j][i] - '1'];
                source[y * width + x] = 1 + p.x + 64 * p.y;
            }
        }
    }

    void paint( drawing &out, pixel outline, pixel shoulder ) const {
        for( int y = 1; y < height - 1; ++y ) {
            for( int x = 1; x < width - 1; ) {
                const int i = y * width + x;
                const int texel = source[i] - 1;
                if( texel < 0 ) {
                    const int sx = x - border - shoulder.x, sy = y - border - shoulder.y;
                    if( sx * sx + sy * sy > 49 &&
                        ( source[i - 1] || source[i + 1] || source[i - width] || source[i + width] ) ) {
                        out.push_back( { x - border, y - border, 1, outline.x, outline.y, true } );
                    }
                    ++x;
                    continue;
                }
                int n = 1;
                while( x + n < width && source[i + n] == source[i] + n && texel % 64 + n < 64 ) {
                    ++n;
                }
                out.push_back( { x - border, y - border, n, texel % 64, texel / 64, false } );
                x += n;
            }
        }
    }
};

inline void arm( drawing &out, const palette &ink, pixel shoulder, pixel elbow, pixel hand,
                 bool rear, bool tall, bool chibi, bool open )
{
    arm_pixels art;
    if( tall ) {
        // Preserve the two different blood-stained hands and the torn cuffs.
        if( rear ) {
            art.place( {{17,41,45},{20,41,46},{24,39,46},{27,36,46},{31,35,44},{36,39,42}},
                       {39,35}, {43,20}, shoulder, elbow );
            art.place( {{14,38,42},{15,34,44},{17,28,45},{20,28,45},{22,29,34},{23,30,34}},
                       {43,19}, {31,20}, elbow, hand );
        } else {
            art.place( {{25,9,16},{29,8,19},{33,8,21},{36,10,23},{40,16,25},{43,20,24}},
                       {23,40}, {12,29}, shoulder, elbow );
            art.place( {{18,12,19},{20,10,19},{22,8,17},{26,8,16},{30,9,16},{32,11,15}},
                       {12,29}, {15,20}, elbow, hand );
        }
    } else {
        // The back biceps is hidden in the idle image. Reuse the matching
        // upper-arm patch from the same skin and keep each original hand.
        if( chibi ) {
            art.place( {{29,15,22},{32,13,24},{36,12,25},{39,11,22},{42,9,19},
                        {46,7,17},{49,6,14},{52,7,12}},
                       {18,36}, {9,50}, shoulder, elbow );
        } else {
            art.place( {{32,20,27},{35,17,29},{40,17,29},{43,14,26},{47,13,23},
                        {51,12,20},{54,11,17},{56,13,16}},
                       {23,39}, {14,53}, shoulder, elbow );
        }
        if( rear && chibi ) {
            art.place( {{47,42,43},{49,40,45},{50,39,53},{52,37,54},{53,39,54},{54,49,53}},
                       {40,51}, {51,50}, elbow, hand, !open );
            art.place( {{47,49,54},{49,47,55},{52,47,54},{54,49,53}},
                       {46,51}, {51,50}, elbow + pixel{ ( hand.x - elbow.x ) / 2, ( hand.y - elbow.y ) / 2 }, hand );
        } else if( rear ) {
            art.place( {{50,46,47},{52,44,49},{53,43,55},{55,42,56},{56,44,54},{57,49,53}},
                       {45,54}, {56,53}, elbow, hand, !open );
            if( open ) {
                art.place( {{49,54,59},{51,54,59},{52,54,60},{54,53,57},{56,54,59},{58,57,57}},
                           {50,54}, {56,53}, elbow + pixel{ ( hand.x - elbow.x ) / 2, ( hand.y - elbow.y ) / 2 }, hand );
            }
        } else if( chibi ) {
            art.place( {{49,6,13},{51,6,16},{54,10,18},{55,13,26},{57,16,23},
                        {59,18,23},{60,19,25},{62,20,23},{63,21,21}},
                       {9,50}, {22,58}, elbow, hand, !open );
        } else {
            art.place( {{51,13,18},{53,11,20},{55,12,22},{57,15,23},{58,17,31},
                        {60,20,28},{62,23,29},{64,23,31},{66,24,27}},
                       {14,53}, {27,61}, elbow, hand, !open );
        }
    }
    if( !tall && !open ) {
        art.clench( hand, elbow, rear, chibi );
    }
    art.paint( out, ink[0], shoulder );
}

inline drawing draw( const fp3d_creature_walk::gait_profile &body, int frame )
{
    using namespace realtime::monster_attack;
    const int tick = frame % span, style = frame / span;
    const bool tall = body.height == 96;
    const bool chibi = body.left == 4;
    const palette ink = tall ? palette{{ {18,27}, {24,41}, {13,27}, {16,30} }} :
                        chibi ? palette{{ {42,41}, {20,46}, {22,32}, {12,46} }} :
                        palette{{ {44,33}, {39,37}, {39,35}, {33,45} }};
    const auto k = sample( tall, tick, style );
    const bool open = tick < 6 || tick >= 44 || style == rake ||
                      ( style == realtime::monster_attack::grab && ( tick < 25 || tick > 40 ) );
    const pixel offset = chibi ? pixel{ -5, -3 } : pixel{};
    drawing out;
    out.reserve( 900 );
    arm( out, ink, ( tall ? pixel{39,35} : pixel{44,43} ) + offset + k.lean,
         k.rear_elbow + offset, k.rear_fist + offset, true, tall, chibi, open );

    // The lowered hand hides part of the pelvis and thigh in the two
    // hunched skins. Trace the missing folds down to the original knees.
    // Spaces leave the gap between the legs open.
    static constexpr const char *trousers[] = {
        "    01122222111", "    01223333221", "   012333322221",
        "   012333322211", "  0123333221111", "  01233322111",
        " 0123322210",     " 012332210"
    };
    static constexpr const char *thigh[] = {
        "   01222221111", "  012333222211", " 0123322221111",
        " 0123322211111", " 0123222221111", "012322222111",
        "01122222111",    "01122221000"
    };
    const palette leg = chibi ? ink : palette{{ {44,33}, {31,61}, {36,64}, {40,66} }};
    // Anchor the complete lower body, including the top of each thigh.
    // Absorb the landing in the spine instead of skipping rows at the knee.
    const int pivot = tall ? 40 : chibi ? 39 : 42;
    const int anchor = tall ? 64 : chibi ? 57 : 60;
    const int first = tall ? 25 : body.top;
    for( int y = first + k.lean.y; y < body.bottom; ++y ) {
        const float weight = std::clamp( float( anchor - y ) / ( anchor - pivot - k.lean.y ), 0.f, 1.f );
        const int v = y - std::lround( k.lean.y * weight );
        const float neck = std::clamp( ( ( tall ? 42 : 48 + offset.y ) - v ) / 8.f, 0.f, 1.f );
        const int dx = std::lround( k.lean.x * ( weight + ( style == bite ? .65f * neck : 0.f ) ) );
        int l = body.left, r = body.right;
        if( tall ) {
            l = v < 38 ? 23 : v < 44 ? 21 : v < 51 ? 19 : body.left;
            r = v < 31 ? 35 : v < 37 ? 40 : body.right;
        } else {
            const int row = v - offset.y;
            if( row >= 48 && row < 60 ) {
                r = offset.x + std::max( 36, 47 - ( row - 48 ) );
            }
            if( row >= 53 && row <= 57 ) {
                r = offset.x + 39;
            }
            if( row >= 60 && row < 68 ) {
                const char *patch = ( chibi ? thigh : trousers )[row - 60];
                const int start = chibi ? 13 : 19;
                int end = start;
                for( int i = 0; patch[i]; ++i ) {
                    if( patch[i] != ' ' ) {
                        const pixel p = leg[patch[i] - '0'];
                        out.push_back( { start + i, y, 1, p.x, p.y, true } );
                    }
                    end = start + i + 1;
                }
                l = end;
            } else if( row >= 41 && row < 60 ) {
                l = offset.x + ( row < 49 ? 26 : row < 57 ? 24 : 32 );
                const int edge = offset.x + 16 + ( row - 41 ) / 3;
                for( int x = edge; x < l; ++x ) {
                    const int shade = x == edge ? 0 : x < edge + 3 ? 1 :
                                      ( row >= 57 && x > edge + 4 && x < edge + 8 ) ? 3 : 2;
                    const pixel p = ink[shade];
                    out.push_back( { x + dx, y, 1, p.x, p.y, true } );
                }
            }
        }
        if( v >= first && v < body.bottom && r > l ) {
            out.push_back( { l + dx, y, r - l, l, v, false } );
        }
    }
    arm( out, ink, ( tall ? pixel{23,40} : pixel{23,39} ) + offset + k.lean,
         k.elbow + offset, k.fist + offset, false, tall, chibi, open );
    return out;
}

template<class Emit>
void mesh( int variant, int frame, bool mirror, bool atlas, bool trim, Emit emit )
{
    const auto &body = fp3d_creature_walk::movement_body( variant );
    const bool crop = atlas && trim;
    const float side = std::max( body.right - body.left, body.bottom - body.top );
    const float w = crop ? side : body.width, h = crop ? side : body.height;
    const float ox = crop ? ( side - body.left - body.right ) * .5f : 0.f;
    const float oy = crop ? ( side - body.top - body.bottom ) * .5f : 0.f;
    // Evaluate a shared edge from the same integer each time. Adding
    // 1 / height to the preceding row can round down by a pixel in SDL.
    const auto rect = [&]( float u0, float v0, float u1, float v1,
                           float x0, float y0, float x1, float y1 ) {
        const auto corner = [&]( float u, float v, float x, float y ) {
            emit( mirror ? 1 - u : u, v, mirror ? 1 - x : x, y );
        };
        if( mirror ) {
            std::swap( u0, u1 );
            std::swap( x0, x1 );
        }
        corner( u0, v1, x0, y1 );
        corner( u1, v1, x1, y1 );
        corner( u1, v0, x1, y0 );
        corner( u0, v0, x0, y0 );
    };
    const int tick = frame % realtime::monster_attack::span;
    if( tick < 3 || tick >= 48 ) {
        rect( 0, 0, 1, 1, 0, 0, 1, 1 );
        return;
    }
    struct cached {
        int variant = 0, pose_frame = -1;
        drawing rows;
    };
    static thread_local std::array<cached, realtime::monster_attack::span> cache;
    auto &entry = cache[tick];
    if( entry.variant != variant || entry.pose_frame != frame ) {
        entry.rows = draw( body, frame );
        entry.pose_frame = frame;
        entry.variant = variant;
    }
    for( const run &row : entry.rows ) {
        const float inset = row.solid ? .4f : 0.f;
        rect( ( row.u + ox + inset ) / w, ( row.v + oy + inset ) / h,
              ( row.u + ox + ( row.solid ? 1 : row.length ) - inset ) / w,
              ( row.v + oy + 1 - inset ) / h,
              ( row.x + ox ) / w, ( row.y + oy ) / h,
              ( row.x + ox + row.length ) / w, ( row.y + oy + 1 ) / h );
    }
}
} // namespace fp3d_hulk_attack
