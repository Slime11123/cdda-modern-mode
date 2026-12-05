#pragma once
#ifndef CATA_SRC_FP3D_VRM_EXPRESSION_H
#define CATA_SRC_FP3D_VRM_EXPRESSION_H

#include <algorithm>
#include <cmath>
#include <string_view>

#include "fp3d_vrm_material_gpu.h"

namespace fp3d_vrm
{
// Shared by the native world and outline vertex passes.
struct vertex_morph_delta {
    std::uint32_t weight_index;
    vec3 position;
    vec3 normal;
    vec3 tangent;
    vec2 uv{};
    std::uint32_t uv_channel = 0;
};

static_assert( sizeof( vertex_morph_delta ) == 52 );

enum class procedural_expression : unsigned { blink, look, mouth, none };

inline procedural_expression expression_group( std::string_view name )
{
    if( name == "blink" || name == "blinkLeft" || name == "blinkRight" ) {
        return procedural_expression::blink;
    }
    if( name == "lookUp" || name == "lookDown" || name == "lookLeft" || name == "lookRight" ) {
        return procedural_expression::look;
    }
    if( name == "aa" || name == "ih" || name == "ou" || name == "ee" || name == "oh" ) {
        return procedural_expression::mouth;
    }
    return procedural_expression::none;
}

struct material_color_delta {
    unsigned material;
    vec4 material_uniforms::*field;
    vec4 delta;
};

struct material_uv_delta {
    unsigned material;
    texture_slot slot;
    vec4 delta;
};

// Bindings are resolved once per model. The model disk cache already persists
// the normalized 0.x and 1.0 definitions used to construct these indices.
class expression_player
{
    public:
        void initialize( const model &resource, const std::vector<std::optional<std::uint32_t>> &node_offsets,
                         std::vector<float> weights, const std::vector<gpu_material> &base ) {
            neutral_ = std::move( weights );
            for( const auto &[name, source] : resource.expressions ) {
                clip value{ expression_group( name ), { source.blink, source.look_at, source.mouth },
                            source.binary, 0.f, {}, {}, {} };
                for( const auto &bind : source.morphs ) {
                    const auto offset = node_offsets[bind.node];
                    if( offset && bind.weight > 0.f ) {
                        const auto id = *offset + bind.target;
                        value.morphs.emplace_back( id, bind.weight );
                        neutral_[id] = 0.f;
                    }
                }
                for( const auto &bind : source.colors ) {
                    const auto field = color_field( bind.property );
                    if( !field ) {
                        continue;
                    }
                    const auto &original = base[bind.material].uniforms.*field;
                    vec4 delta{};
                    const unsigned n = field == &material_uniforms::base ? 4 : 3;
                    const float strength = field == &material_uniforms::emission_toony ?
                                           resource.materials[bind.material].emissive_strength : 1.f;
                    for( unsigned i = 0; i < n; ++i ) {
                        delta[i] = bind.target[i] * strength - original[i];
                    }
                    value.colors.push_back( { bind.material, field, delta } );
                }
                for( const auto &bind : source.texture_transforms ) {
                    const auto &material = base[bind.material];
                    for( unsigned i = 0; i < texture_slot_count; ++i ) {
                        if( i == matcap_slot || !material.textures[i] ) {
                            continue;
                        }
                        const auto &original = material.uniforms.texture_transform[i].offset_scale;
                        value.uvs.push_back( { bind.material, static_cast<texture_slot>( i ),
                                               { bind.offset[0] - original[0], bind.offset[1] - original[1],
                                                 bind.scale[0] - original[2], bind.scale[1] - original[3] } } );
                    }
                }
                // A preset with no rendered targets cannot override another preset.
                if( !value.morphs.empty() || !value.colors.empty() || !value.uvs.empty() ) {
                    clips_.emplace( name, std::move( value ) );
                }
            }
            if( !has( "blink" ) ) {
                const bool use_combined = !has( "blinkLeft" ) && !has( "blinkRight" ) &&
                                          bind_eyelids( resource, node_offsets, "blink" );
                if( !use_combined ) {
                    bind_eyelids( resource, node_offsets, "blinkLeft" );
                    bind_eyelids( resource, node_offsets, "blinkRight" );
                }
            }
            dirty_ = true;
        }

        bool has( std::string_view name ) const {
            return clips_.find( name ) != clips_.end();
        }

        std::size_t size() const {
            return clips_.size();
        }

        bool uses_eyelid_fallback() const {
            return eyelid_fallback_;
        }

        void weight( std::string_view name, float weight ) {
            auto found = clips_.find( name );
            if( found == clips_.end() ) {
                return;
            }
            auto &value = found->second;
            weight = std::isfinite( weight ) ? std::clamp( weight, 0.f, 1.f ) : 0.f;
            if( value.binary ) {
                weight = weight > .5f ? 1.f : 0.f;
            }
            dirty_ = dirty_ || value.weight != weight;
            value.weight = weight;
        }

        bool resolve( const std::vector<gpu_material> &base, std::vector<float> &weights,
                      std::vector<material_uniforms> &materials ) {
            if( !dirty_ ) {
                return false;
            }
            weights = neutral_;
            materials.resize( base.size() );
            for( std::size_t i = 0; i < base.size(); ++i ) {
                materials[i] = base[i].uniforms;
            }
            std::array<float, 3> suppression{};
            for( const auto &entry : clips_ ) {
                const auto &value = entry.second;
                if( value.weight == 0.f ) {
                    continue;
                }
                for( unsigned i = 0; i < suppression.size(); ++i ) {
                    if( static_cast<unsigned>( value.group ) == i ) {
                        continue;
                    }
                    switch( value.overrides[i] ) {
                        case override_mode::block:
                            suppression[i] = 1.f;
                            break;
                        case override_mode::blend:
                            suppression[i] = std::min( 1.f, suppression[i] + value.weight );
                            break;
                        case override_mode::none:
                            break;
                    }
                }
            }
            for( const auto &entry : clips_ ) {
                const auto &value = entry.second;
                float amount = value.weight;
                if( value.group != procedural_expression::none ) {
                    const float blocked = suppression[static_cast<unsigned>( value.group )];
                    amount *= value.binary && blocked > 0.f ? 0.f : 1.f - blocked;
                }
                if( amount == 0.f ) {
                    continue;
                }
                for( const auto &[target, weight] : value.morphs ) {
                    weights[target] += amount * weight;
                }
                for( const auto &bind : value.colors ) {
                    accumulate( materials[bind.material].*bind.field, bind.delta, amount );
                }
                for( const auto &bind : value.uvs ) {
                    accumulate( materials[bind.material].texture_transform[bind.slot].offset_scale, bind.delta, amount );
                }
            }
            dirty_ = false;
            return true;
        }

    private:
        struct clip {
            procedural_expression group;
            std::array<override_mode, 3> overrides;
            bool binary;
            float weight;
            std::vector<std::pair<std::uint32_t, float>> morphs;
            std::vector<material_color_delta> colors;
            std::vector<material_uv_delta> uvs;
        };

        static std::string_view eyelid_preset( const std::string &target ) {
            std::string name;
            for( const unsigned char c : target ) {
                if( c >= 'A' && c <= 'Z' ) {
                    name.push_back( c - 'A' + 'a' );
                } else if( c >= 'a' && c <= 'z' ) {
                    name.push_back( c );
                } else if( c != '_' && c != '-' && c != ' ' && c != '.' ) {
                    return {};
                }
            }
            if( name == "blink" || name == "eyeblink" || name == "eyesclosed" || name == "eyeclose" ) {
                return "blink";
            }
            if( name == "blinkl" || name == "blinkleft" || name == "eyeblinkleft" || name == "eyeclosel" ) {
                return "blinkLeft";
            }
            if( name == "blinkr" || name == "blinkright" || name == "eyeblinkright" || name == "eyecloser" ) {
                return "blinkRight";
            }
            return {};
        }

        bool bind_eyelids( const model &resource,
                           const std::vector<std::optional<std::uint32_t>> &node_offsets, std::string_view preset ) {
            if( has( preset ) ) {
                return false;
            }
            clip value{ procedural_expression::blink, {}, false, 0.f, {}, {}, {} };
            for( std::size_t i = 0; i < node_offsets.size(); ++i ) {
                if( !node_offsets[i] ) {
                    continue;
                }
                const auto &mesh = resource.meshes[*resource.nodes[i].mesh];
                const auto &names = mesh.morph_names;
                const auto found = std::find_if( names.begin(), names.end(), [&]( const std::string &name ) {
                    return eyelid_preset( name ) == preset;
                } );
                if( found != names.end() ) {
                    const auto target = static_cast<std::uint32_t>( found - names.begin() );
                    const bool deforms = std::any_of( mesh.primitives.begin(), mesh.primitives.end(),
                    [target]( const primitive & draw ) {
                        const auto &deltas = draw.morphs[target].positions;
                        return std::any_of( deltas.begin(), deltas.end(), []( const vec3 &delta ) { return delta != vec3{}; } );
                    } );
                    if( !deforms ) {
                        continue;
                    }
                    const auto id = *node_offsets[i] + target;
                    value.morphs.emplace_back( id, 1.f );
                    neutral_[id] = 0.f;
                }
            }
            if( value.morphs.empty() ) {
                return false;
            }
            eyelid_fallback_ = true;
            clips_.emplace( std::string( preset ), std::move( value ) );
            return true;
        }

        static vec4 material_uniforms::*color_field( std::string_view type ) {
            if( type == "color" ) {
                return &material_uniforms::base;
            }
            if( type == "emissionColor" ) {
                return &material_uniforms::emission_toony;
            }
            if( type == "shadeColor" ) {
                return &material_uniforms::shade_shift;
            }
            if( type == "matcapColor" ) {
                return &material_uniforms::matcap_gi;
            }
            if( type == "rimColor" ) {
                return &material_uniforms::rim_mix;
            }
            if( type == "outlineColor" ) {
                return &material_uniforms::outline_color_mix;
            }
            return nullptr;
        }

        static void accumulate( vec4 &result, const vec4 &delta, float weight ) {
            for( unsigned i = 0; i < result.size(); ++i ) {
                result[i] += weight * delta[i];
            }
        }

        std::map<std::string, clip, std::less<>> clips_;
        std::vector<float> neutral_;
        bool eyelid_fallback_ = false;
        bool dirty_ = false;
};
} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_EXPRESSION_H
