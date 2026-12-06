#pragma once
#ifndef CATA_SRC_FP3D_PLAYER_FADE_VISIBILITY_H
#define CATA_SRC_FP3D_PLAYER_FADE_VISIBILITY_H

#include <initializer_list>
#include <string>
#include <string_view>

namespace fp3d_player_model
{
namespace fade_visibility
{
inline bool ascii_upper( char c )
{
    return c >= 'A' && c <= 'Z';
}

inline bool ascii_lower( char c )
{
    return c >= 'a' && c <= 'z';
}

// Blender exports numerical suffixes and artists mix spaces, dots, underscores
// and CamelCase. Split semantic words without doing locale-dependent byte case
// conversion or testing arbitrary Latin substrings inside a material name.
inline std::string name_words( std::string_view name )
{
    std::string result( 1, ' ' );
    for( size_t i = 0; i < name.size(); ++i ) {
        const char c = name[i];
        if( ascii_upper( c ) ) {
            if( i > 0 && ( ascii_lower( name[i - 1] ) ||
                           ( ascii_upper( name[i - 1] ) && i + 1 < name.size() && ascii_lower( name[i + 1] ) ) ) ) {
                result.push_back( ' ' );
            }
            result.push_back( static_cast<char>( c + ( 'a' - 'A' ) ) );
        } else if( ascii_lower( c ) || static_cast<unsigned char>( c ) >= 0x80 ) {
            result.push_back( c );
        } else if( result.back() != ' ' ) {
            result.push_back( ' ' );
        }
    }
    result.push_back( ' ' );
    return result;
}

inline bool has_any( std::string_view name, std::initializer_list<std::string_view> matches )
{
    for( const auto match : matches ) {
        if( name.find( match ) != std::string_view::npos ) {
            return true;
        }
    }
    return false;
}

inline bool feature_name( std::string_view name )
{
    return has_any( name, { " eye ", " eyes ", " iris ", " pupil ", " cornea ", " sclera ",
                            " eyelid ", " eyelids ", " eyelash ", " eyelashes ", " eyebrow ", " eyebrows ",
                            " eye lid ", " eye lash ", " eye brow ",
                            " mouth ", " lip ", " lips ", " teeth ", " tongue ",
                            "眼球", "瞳孔", "虹膜", "眼白", "眼睛", "睫毛", "眉毛", "嘴唇", "口腔",
                            "牙齿", "牙齒", "まつ毛", "まつげ", "まぶた", "白目", "黒目",
                            " 瞳 ", " 目 ", " 眉 ", " 口 ", " 舌 ", " 歯 " } );
}

inline bool face_name( std::string_view name )
{
    return has_any( name, { " face ", " facial ", " facebase ", "顔", "顏", "颜面", "面部",
                            "脸", "臉" } );
}

inline bool distinct_attachment( std::string_view name )
{
    return has_any( name, { " hair ", " hairband ", " hairpin ", " bangs ", " ponytail ",
                            " beard ", " glasses ", " goggles ", " mask ", " earring ", " accessory ",
                            " ear ", " ears ", " tail ", " clothes ", " clothing ", " dress ",
                            " outfit ", " shirt ", " shoes ", " hat ", " hood ", " helmet ",
                            "头发", "頭髮", "前髪", "後髪", " 髪 ", "配饰", "配飾", "发饰",
                            "髮飾", "耳环", "耳環", "口罩", "首饰", "首飾", "衣服", "裙", "帽" } );
}

inline bool ambiguous_body( std::string_view name )
{
    return has_any( name, { " body ", " skin ", " torso ", " merged ", " combined ",
                            "身体", "身體", "躯干", "軀幹", "皮肤", "皮膚", " 体 ", " 肌 " } );
}
} // namespace fade_visibility

inline bool hide_facial_geometry_during_fade( std::string_view node_name,
        std::string_view material_name )
{
    using namespace fade_visibility;
    const auto node = name_words( node_name );
    const auto material = name_words( material_name );

    // A mesh explicitly dedicated to a small detail can reuse a hair material
    // (e.g. eyebrows). Do not equate a joint named "head" with facial geometry.
    if( !distinct_attachment( node ) && !ambiguous_body( node ) && feature_name( node ) ) {
        return true;
    }
    if( distinct_attachment( material ) ) {
        return false;
    }
    // A body/mesh node can group several materials; use the primitive's own
    // material when it names a face detail. Generic skin can cover the model.
    if( feature_name( material ) || ( face_name( material ) &&
                                       !has_any( material, { " body ", " torso ", " merged ", " combined ",
                                                            "身体", "身體", "躯干", "軀幹" } ) ) ) {
        return true;
    }
    return face_name( node ) && !distinct_attachment( node ) && !ambiguous_body( node ) &&
           !ambiguous_body( material );
}
} // namespace fp3d_player_model

#endif // CATA_SRC_FP3D_PLAYER_FADE_VISIBILITY_H
