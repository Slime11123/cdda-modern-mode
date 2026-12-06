#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <string>

#include "catch/catch.hpp"
#include "options.h"
#include "cata_scope_helpers.h"

#include "fp3d_iris_layout.h"
#include "fp3d_mmd_actions.h"
#include "fp3d_mmd_rig.h"
#include "fp3d_player_model_loader.h"
#include "fp3d_vrm_cache.h"
#include "fp3d_vrm_catalog.h"
#include "fp3d_vrm_loader.h"
#include "fp3d_vrm_retarget.h"
#include "fp3d_vrm_rotation.h"
#include "path_info.h"

namespace
{
namespace fs = std::filesystem;

void append_u32( std::string &bytes, std::uint32_t value )
{
    for( int i = 0; i < 4; ++i ) {
        bytes.push_back( static_cast<char>( value & 255 ) );
        value >>= 8;
    }
}

std::string glb( std::string json, const std::string &embedded = "" )
{
    json.append( ( 4 - json.size() % 4 ) % 4, ' ' );
    std::string bytes = "glTF";
    append_u32( bytes, 2 );
    append_u32( bytes, 20 + json.size() + ( embedded.empty() ? 0 : 8 + embedded.size() ) );
    append_u32( bytes, json.size() );
    bytes += "JSON";
    bytes += json;
    if( !embedded.empty() ) {
        append_u32( bytes, embedded.size() );
        bytes.append( "BIN\0", 4 );
        bytes += embedded;
    }
    return bytes;
}

void write_binary( const fs::path &path, const std::string &bytes )
{
    std::ofstream file( path, std::ios::binary );
    file.write( bytes.data(), bytes.size() );
    REQUIRE( file.good() );
}

std::string pmx21_fixture( bool with_physics = false, std::uint32_t first_vertex_x = 0 )
{
    std::string bytes = "PMX ";
    append_u32( bytes, 0x40066666 ); // 2.1 as little-endian IEEE 754.
    bytes.append( "\x08\x00\x00\x01\x01\x01\x01\x01\x01", 9 );
    const auto utf16 = [&]( std::u16string_view text ) {
        append_u32( bytes, text.size() * 2 );
        for( const auto character : text ) {
            bytes.push_back( static_cast<char>( character & 255 ) );
            bytes.push_back( static_cast<char>( character >> 8 ) );
        }
    };
    utf16( u"模型テスト" );
    utf16( u"Model" );
    utf16( {} );
    utf16( {} );
    constexpr std::uint32_t one = 0x3f800000;
    constexpr std::uint32_t two = 0x40000000;
    append_u32( bytes, 3 );
    for( int vertex = 0; vertex < 3; ++vertex ) {
        append_u32( bytes, vertex == 0 ? first_vertex_x : with_physics && vertex == 1 ? one : 0 );
        append_u32( bytes, with_physics ? vertex < 2 ? two : one : 0 );
        bytes.append( 7 * 4 + 2, '\0' ); // Remaining position, normal, UV, BDEF1 and edge scale.
    }
    append_u32( bytes, with_physics ? 3 : 0 );
    if( with_physics ) {
        bytes.append( "\0\1\2", 3 );
    }
    append_u32( bytes, 1 );
    utf16( u"textures\\one.bmp" );
    append_u32( bytes, with_physics ? 1 : 0 );
    if( with_physics ) {
        utf16( u"Cloth" );
        utf16( {} );
        for( int value = 0; value < 4; ++value ) {
            append_u32( bytes, one ); // Diffuse white.
        }
        bytes.append( 49, '\0' );
        bytes.append( "\xff\xff\0\1\0", 5 ); // No textures, no sphere map, shared Toon slot zero.
        utf16( {} );
        append_u32( bytes, 3 );
    }
    append_u32( bytes, 2 ); // Bones.
    utf16( u"下半身" );
    utf16( u"Hips" );
    bytes.append( 12, '\0' ); // Position.
    bytes.push_back( static_cast<char>( 0xff ) ); // No parent.
    append_u32( bytes, 0 ); // Deformation layer.
    bytes.append( "\0\x0c", 2 ); // Fixed and local axes.
    bytes.append( 12, '\0' ); // Tail offset.
    for( const auto axis : { one, 0u, 0u, 0u, one, 0u, 0u, 0u, one } ) {
        append_u32( bytes, axis );
    }
    utf16( u"頭" );
    utf16( u"Head" );
    append_u32( bytes, 0 );
    append_u32( bytes, one );
    append_u32( bytes, 0 );
    bytes.push_back( '\0' ); // Parent is the first bone.
    bytes.append( 4 + 2 + 12, '\0' ); // Layer, flags, tail offset.
    append_u32( bytes, 5 );
    const auto morph = [&]( std::u16string_view name, unsigned type ) {
        utf16( name );
        utf16( {} );
        bytes.push_back( '\0' ); // Panel.
        bytes.push_back( static_cast<char>( type ) );
        append_u32( bytes, 1 );
    };
    morph( u"まばたき", 1 );
    bytes.push_back( '\0' );
    append_u32( bytes, one );
    bytes.append( 8, '\0' );
    morph( u"Group", 0 );
    bytes.push_back( '\0' );
    append_u32( bytes, 0x3f400000 ); // 0.75 * blink.
    morph( u"Flip", 9 );
    bytes.push_back( '\1' );
    append_u32( bytes, one );
    morph( u"UV", 3 );
    bytes.push_back( '\0' );
    append_u32( bytes, one );
    bytes.append( 12, '\0' );
    morph( u"Bone", 2 );
    bytes.push_back( '\1' );
    append_u32( bytes, 0 );
    append_u32( bytes, one );
    bytes.append( 16, '\0' );
    append_u32( bytes, one );
    append_u32( bytes, 0 ); // Display frames.
    append_u32( bytes, with_physics ? 2 : 0 );
    if( with_physics ) {
        for( int body = 0; body < 2; ++body ) {
            utf16( {} );
            utf16( {} );
            bytes.push_back( static_cast<char>( body ) );
            bytes.append( 4, '\0' ); // Group, mask and sphere type.
            append_u32( bytes, 0x3e800000 ); // Radius.
            bytes.append( 12, '\0' );
            append_u32( bytes, body == 0 ? 0 : one );
            bytes.append( 16, '\0' ); // Rotation and joint properties.
            append_u32( bytes, one ); // Mass.
            bytes.append( 16, '\0' );
            bytes.push_back( static_cast<char>( body ) );
        }
        append_u32( bytes, 6 );
        for( int type = 0; type < 6; ++type ) {
            utf16( {} );
            utf16( {} );
            bytes.push_back( static_cast<char>( type ) );
            bytes.append( "\0\1", 2 );
            bytes.append( 8 * 12, '\0' );
        }
        append_u32( bytes, 1 );
        utf16( {} );
        utf16( {} );
        bytes.append( 6, '\0' ); // Triangle mesh, material, collision group, mask and flags.
        bytes.append( 8, '\0' ); // Bending distance and clusters.
        append_u32( bytes, one ); // Mass.
        append_u32( bytes, 0x3d000000 ); // Collision margin.
        append_u32( bytes, 0 ); // Aero mode.
        append_u32( bytes, one ); // Velocity correction.
        bytes.append( 17 * 4, '\0' );
        bytes.append( 4 * 4, '\0' );
        for( int value = 0; value < 3; ++value ) {
            append_u32( bytes, one );
        }
        append_u32( bytes, 0 ); // Anchors.
        append_u32( bytes, 2 );
        bytes.append( "\0\1", 2 );
    } else {
        bytes.append( 8, '\0' ); // Joint and soft body counts.
    }
    return bytes;
}

std::string vmd_fixture( std::uint32_t displacement = 0x3f800000 )
{
    std::string bytes = "Vocaloid Motion Data 0002";
    bytes.resize( 50, '\0' );
    append_u32( bytes, 2 );
    for( const auto frame : { 0u, 30u } ) {
        bytes.append( "\x89\xba\x94\xbc\x90\x67", 6 ); // 下半身 in CP932.
        bytes.append( 9, '\0' );
        append_u32( bytes, frame );
        append_u32( bytes, 0 );
        append_u32( bytes, frame ? displacement : 0 );
        bytes.append( 4 * 4, '\0' ); // Z translation and quaternion vector.
        append_u32( bytes, 0x3f800000 );
        bytes.append( 64, '\0' );
    }
    append_u32( bytes, 0 ); // Morph keys.
    append_u32( bytes, 1 ); // Camera keys have their own track and duration.
    append_u32( bytes, 6000 );
    bytes.append( 57, '\0' );
    return bytes;
}

const char *vrm_test_json = R"({"asset":{"version":"2.0"},
  "scenes":[{"nodes":[0]}],"scene":0,
  "nodes":[{"mesh":0,"children":[1,9,12]},
    {"children":[2,3,6]}, {}, {"children":[4]}, {"children":[5]}, {},
    {"children":[7]}, {"children":[8]}, {}, {"children":[10]}, {"children":[11]}, {},
    {"children":[13]}, {"children":[14]}, {}],
  "meshes":[{"primitives":[{"attributes":{"POSITION":0},"material":0}]}],
  "materials":[{"alphaMode":"MASK","alphaCutoff":0.4,"doubleSided":true,
    "extensions":{"VRMC_materials_mtoon":{"specVersion":"1.0","shadeColorFactor":[0.2,0.3,0.4],
      "outlineWidthMode":"worldCoordinates","outlineWidthFactor":0.015}}}],
  "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}],
  "bufferViews":[{"buffer":0,"byteLength":36}],"buffers":[{"byteLength":36}],
  "extensions":{"VRMC_vrm":{"specVersion":"1.0",
    "meta":{"name":"Parser coverage","authors":["Test"],"allowRedistribution":false},
    "humanoid":{"humanBones":{"hips":{"node":0},"spine":{"node":1},"head":{"node":2},
      "leftUpperArm":{"node":3},"leftLowerArm":{"node":4},"leftHand":{"node":5},
      "rightUpperArm":{"node":6},"rightLowerArm":{"node":7},"rightHand":{"node":8},
      "leftUpperLeg":{"node":9},"leftLowerLeg":{"node":10},"leftFoot":{"node":11},
      "rightUpperLeg":{"node":12},"rightLowerLeg":{"node":13},"rightFoot":{"node":14}}},
    "lookAt":{"type":"expression","offsetFromHeadBone":[0,0.1,0]},
    "expressions":{"preset":{"blink":{"isBinary":true,"overrideLookAt":"blend",
      "materialColorBinds":[{"material":0,"type":"color","targetValue":[1,0,0,1]}]}}}},
    "VRMC_springBone":{"specVersion":"1.0","colliders":[{"node":0,
       "shape":{"capsule":{"offset":[0,0,0],"radius":0.1,"tail":[0,0.5,0]}}}],
       "colliderGroups":[{"colliders":[0]}],"springs":[{"colliderGroups":[0],"joints":[{"node":3},{"node":4}]}]}}})";

} // namespace

TEST_CASE( "PMX catalog confines external textures and preserves recursive Unicode paths", "[fp3d][mmd]" )
{
    const auto root = fs::u8path( PATH_INFO::user_dir() ) / "pmx-catalog-test";
    const auto file = root / fs::u8path( u8"人物/日本語.PMX" );
    const auto textures = file.parent_path() / "textures";
    REQUIRE( fs::create_directories( textures ) );
    write_binary( file, pmx21_fixture() );
    write_binary( root / "outside.bmp", "abcd" );

    std::string bitmap = "BM";
    for( const auto field : { 58u, 0u, 54u, 40u, 1u, 1u, 0x00180001u } ) {
        append_u32( bitmap, field );
    }
    bitmap.append( 24, '\0' );
    bitmap.append( "\x33\x22\x11\0", 4 );
    write_binary( textures / "one.bmp", bitmap );

    fp3d_player_model::model_catalog catalog( root );
    const std::string id = u8"人物/日本語.PMX";
    const auto model = fp3d_player_model::load_selected_model( catalog, id, {} );
    CHECK( catalog.entries().at( id ).name == u8"模型テスト" );
    CHECK( model->format == fp3d_vrm::format_version::pmx21 );
    REQUIRE( model->pmx );
    REQUIRE( model->pmx_rig );
    CHECK( model->humanoid.at( "hips" ) == 0 );
    CHECK( model->humanoid.at( "head" ) == 1 );
    CHECK( model->nodes.at( 1 ).parent == 0 );
    fp3d_mmd::pose_evaluator evaluator( model->pmx, model->pmx_rig );
    fp3d_mmd::bone_control control;
    control.transform.translation = { 1.f, 0.f, 0.f };
    control.transform.rotation = { .5f, 0.f, 0.f, .8660254f };
    control.use_local_basis = true;
    const auto &pose = evaluator.evaluate( 0.f, { control } );
    REQUIRE( pose.bones.size() == 2 );
    CHECK( pose.bones[0].translation == std::array<float, 3>{ 0.f, 1.f, 0.f } );
    CHECK( pose.bones[0].rotation == std::array<float, 4>{ 0.f, 0.f, 0.f, 1.f } );
    CHECK( pose.bones[1].translation == std::array<float, 3>{ 0.f, 1.f, 0.f } );
    const auto &morph_pose = evaluator.evaluate( 0.f, {}, { { 2, 1.f }, { 3, .5f }, { 4, 1.f } } );
    CHECK( morph_pose.morph_weights.at( 0 ) == Approx( .75f ) );
    CHECK( morph_pose.morph_weights.at( 3 ) == Approx( .5f ) );
    CHECK( morph_pose.bones.at( 1 ).translation[1] == Approx( 1.f ) );

    const auto motions = file.parent_path() / "motions" / fs::u8path( u8"日本語" );
    REQUIRE( fs::create_directories( motions ) );
    const auto motion_path = motions / "walk.vmd";
    write_binary( motion_path, vmd_fixture() );
    const auto clips = fp3d_player_model::read_vmd_actions( catalog, id );
    constexpr auto walk = fp3d_player_model::player_action::walk;
    CHECK( clips.at( static_cast<unsigned>( walk ) ).duration == 1.f );
    fp3d_player_model::mmd_action_player motion( model, nullptr, clips );
    REQUIRE( motion.uses_vmd( walk ) );
    const auto &mid = motion.evaluate( fp3d_player_model::animation_sample{ walk, .5f } );
    CHECK( mid.bones.at( 0 ).translation[1] == Approx( .5f ).margin( .01f ) );
    fp3d_player_model::face_view camera;
    camera.head_pitch = 45.f;
    const auto &looking_down = motion.evaluate( fp3d_player_model::animation_sample{ walk, .5f }, camera );
    CHECK( looking_down.bones.at( 0 ).translation[1] == Approx( .5f ).margin( .01f ) );
    CHECK( looking_down.bones.at( 1 ).rotation[0] < -.25f );
    fp3d_player_model::face_view sleeping;
    sleeping.auto_blink = false;
    sleeping.sleeping = true;
    const auto &eyes_closed = motion.evaluate( fp3d_player_model::animation_sample{ walk, .5f }, sleeping );
    CHECK( eyes_closed.morph_weights.at( 0 ) == Approx( 1.f ) );

    fp3d_player_model::model vrm;
    vrm.nodes.resize( 1 );
    vrm.humanoid["hips"] = 0;
    fp3d_vrm::retargeted_animations retargeted;
    retargeted.nodes.push_back( 0 );
    CHECK( fp3d_player_model::apply_vmd_actions( clips, vrm, retargeted ) == 1 );
    CHECK( retargeted.clips.at( static_cast<unsigned>( walk ) ).frames.back().hips_translation[1] ==
           Approx( .08f ).margin( .0001f ) );
    REQUIRE( fs::remove( motion_path ) );
    REQUIRE( fs::remove( motions ) );
    REQUIRE( fs::remove( motions.parent_path() ) );
    REQUIRE( model->textures.size() == 1 );
    CHECK( model->textures.front().image == 1 );
    CHECK( model->images.at( 1 ).rgba == std::vector<std::uint8_t>{ 0x11, 0x22, 0x33, 0xff } );
    CHECK( catalog.read_companion_file( id, "textures\\one.bmp", 1024 ) == bitmap );
    CHECK_THROWS( catalog.read_companion_file( id, "../outside.bmp", 1024 ) );
    CHECK_THROWS( catalog.read_companion_file( id, "textures/../../outside.bmp", 1024 ) );
    CHECK_THROWS( catalog.read_companion_file( id, "/outside.bmp", 1024 ) );
    CHECK_THROWS( catalog.read_companion_file( id, "textures/one.bmp:stream", 1024 ) );
    CHECK_THROWS( catalog.read_companion_file( id, "textures/one.bmp", 8 ) );

    REQUIRE( fs::remove( textures / "one.bmp" ) );
    const auto fallback = fp3d_player_model::load_selected_model( catalog, id, {} );
    CHECK( fallback->textures.at( 0 ).image == 0 );
    CHECK( fallback->content_hash != model->content_hash );

    REQUIRE( fs::remove( textures ) );
    REQUIRE( fs::remove( file ) );
    REQUIRE( fs::remove( file.parent_path() ) );
    REQUIRE( fs::remove( root / "outside.bmp" ) );
    REQUIRE( fs::remove( root ) );
}

TEST_CASE( "PMX 2.1 physics steps triangle cloth and resets independently of animation time", "[fp3d][mmd]" )
{
    const auto model = fp3d_mmd::parse( pmx21_fixture( true ) );
    const auto rig = std::make_shared<const fp3d_mmd::rig_description>(
                         fp3d_mmd::describe_rig( *model.pmx ) );
    CHECK( rig->soft_vertices == std::vector<std::uint32_t>{ 0, 1, 2 } );
    fp3d_mmd::pose_evaluator evaluator( model.pmx, rig );
    fp3d_mmd::physics_frame physics;
    physics.quality = 2;
    physics.reset = true;
    const auto &initial = evaluator.evaluate( 29.f, {}, {}, physics );
    CHECK( initial.physics_bodies == 2 );
    CHECK( initial.physics_joints == 6 );
    CHECK( initial.physics_soft_bodies == 1 );
    REQUIRE( initial.soft_vertices.size() == 1 );
    CHECK( initial.soft_vertices.front().slot == 2 );
    const auto rest = initial.soft_vertices.front().position;
    physics.reset = false;
    physics.seconds = 1.f / 60.f;
    physics.wind[0] = 1.5f;
    const auto &wrapped = evaluator.evaluate( 0.f, {}, {}, physics );
    CHECK( wrapped.physics_steps == 1 );
    REQUIRE( wrapped.soft_vertices.size() == 1 );
    CHECK( wrapped.soft_vertices.front().position[0] > rest[0] );
    const auto &reset = evaluator.evaluate( 0.f, {}, {}, { {}, 0.f, 2, true } );
    REQUIRE( reset.soft_vertices.size() == 1 );
    CHECK( reset.soft_vertices.front().position == rest );
    const auto &off = evaluator.evaluate( 0.f );
    CHECK( off.physics_steps == 0 );
    CHECK( off.soft_vertices.empty() );
}

TEST_CASE( "VRM catalog indexes both versions and refreshes Unicode paths", "[fp3d][vrm]" )
{
    const auto folder = fs::u8path( PATH_INFO::user_dir() ) / "vrm-catalog-test";
    REQUIRE( fs::create_directory( folder ) );
    const auto models = folder / "playermodels";
    fp3d_vrm::model_catalog catalog( models );
    REQUIRE( catalog.refresh() );
    CHECK( fs::is_directory( models ) );
    CHECK( catalog.entries().empty() );

    const auto directory = models / fs::u8path( u8"模型" );
    REQUIRE( fs::create_directory( directory ) );
    const std::string model_id = u8"模型/日本語 モデル.VRM";
    const auto model_path = models / fs::u8path( model_id );
    const std::string modern = glb( u8R"({"asset":{"version":"2.0"},"extensions":{
      "VRMC_vrm":{"specVersion":"1.0","humanoid":{},"lookAt":{},"expressions":{},"meta":{
      "name":"测试人物","authors":["作者"],"version":"sample","thumbnailImage":0}},"VRMC_springBone":{}},
      "images":[{"mimeType":"image/png","bufferView":0}],
      "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":4}],"buffers":[{"byteLength":4}]})",
                                    "THMB" );
    const std::string legacy = glb( R"({"extensions":{"VRM":{"specVersion":"0.0",
      "meta":{"title":"Legacy","author":"Artist","texture":0},"humanoid":{},
      "blendShapeMaster":{},"firstPerson":{},"secondaryAnimation":{}}},"textures":[{"source":0}],
      "images":[{"uri":"../outside.png","mimeType":"image/png","bufferView":0}],
      "bufferViews":[{"buffer":0,"byteLength":4}]})", "THMB" );
    write_binary( model_path, modern );
    write_binary( models / "old.vrm", legacy );
    write_binary( models / "ignored.glb", modern );
    write_binary( models / "broken.vrm", "truncated" );

    REQUIRE( catalog.refresh() );
    REQUIRE( catalog.entries().size() == 3 );
    const auto &modern_entry = catalog.entries().at( model_id );
    CHECK( modern_entry.name == u8"测试人物" );
    CHECK( modern_entry.authors == std::vector<std::string>{ u8"作者" } );
    CHECK( modern_entry.version == "sample" );
    CHECK( modern_entry.format == fp3d_vrm::format_version::vrm1 );
    CHECK( modern_entry.humanoid );
    CHECK( modern_entry.expressions );
    CHECK( modern_entry.look_at );
    CHECK( modern_entry.spring_bones );
    CHECK( modern_entry.error.empty() );
    CHECK( catalog.read_model( model_id ) == modern );
    CHECK( catalog.read_thumbnail( model_id ) == std::string( "THMB" ) );
    const auto &legacy_entry = catalog.entries().at( "old.vrm" );
    CHECK( legacy_entry.name == "Legacy" );
    CHECK( legacy_entry.format == fp3d_vrm::format_version::vrm0 );
    CHECK_FALSE( catalog.read_thumbnail( "old.vrm" ) );
    CHECK_FALSE( catalog.entries().at( "broken.vrm" ).error.empty() );
    CHECK_THROWS( catalog.read_model( "../outside.vrm" ) );

    const auto old_time = fs::last_write_time( model_path );
    std::string modified = modern;
    modified.replace( modified.find( "sample" ), 6, "update" );
    write_binary( model_path, modified );
    fs::last_write_time( model_path, old_time );
    CHECK_THROWS( catalog.read_model( model_id ) );
    CHECK_THROWS( catalog.verify_model( model_id ) );
    REQUIRE( catalog.refresh() );
    CHECK( catalog.entries().at( model_id ).version == "update" );
    fs::rename( model_path, models / "moved.vrm" );
    REQUIRE( fs::remove( models / "old.vrm" ) );
    REQUIRE( catalog.refresh() );
    CHECK( catalog.entries().count( model_id ) == 0 );
    CHECK( catalog.entries().count( "old.vrm" ) == 0 );
    CHECK( catalog.read_model( "moved.vrm" ) == modified );

    REQUIRE( fs::remove( models / "moved.vrm" ) );
    REQUIRE( fs::remove( models / "ignored.glb" ) );
    REQUIRE( fs::remove( models / "broken.vrm" ) );
    REQUIRE( fs::remove( directory ) );
    REQUIRE( fs::remove( models ) );
    REQUIRE( fs::remove( folder ) );
}

TEST_CASE( "VRM 1.0 parser validates geometry and extension data", "[fp3d][vrm]" )
{
    const float vertices[] = { 0, 0, 0, 1, 0, 0, 0, 1, 0 };
    std::string binary( reinterpret_cast<const char *>( vertices ), sizeof( vertices ) );
    const auto parsed = fp3d_vrm::load_model( glb( vrm_test_json, binary ) );
    CHECK( parsed.format == fp3d_vrm::format_version::vrm1 );
    CHECK( parsed.content_hash.size() == 64 );
    CHECK( parsed.metadata.name == "Parser coverage" );
    CHECK( parsed.metadata.license.at( "allowRedistribution" ) == "false" );
    CHECK( parsed.humanoid.size() == 15 );
    REQUIRE( parsed.meshes.size() == 1 );
    const auto &draw = parsed.meshes[0].primitives.at( 0 );
    CHECK( draw.indices == std::vector<std::uint32_t>{ 0, 1, 2 } );
    CHECK( draw.vertices.at( 2 ).position[1] == 1 );
    REQUIRE( parsed.materials.at( 0 ).toon );
    CHECK( parsed.materials.at( 0 ).alpha == fp3d_vrm::alpha_mode::mask );
    CHECK( parsed.materials.at( 0 ).two_sided );
    CHECK( parsed.materials.at( 0 ).toon->outline == fp3d_vrm::outline_mode::world );
    CHECK( parsed.expressions.at( "blink" ).look_at == fp3d_vrm::override_mode::blend );
    CHECK( parsed.expressions.at( "blink" ).colors.size() == 1 );
    REQUIRE( parsed.gaze );
    CHECK( parsed.gaze->use_expressions );
    REQUIRE( parsed.colliders.at( 0 ).tail );
    CHECK( parsed.springs.at( 0 ).joints.size() == 2 );

    std::string invalid = vrm_test_json;
    const std::string buffer = "\"buffers\":[{";
    invalid.insert( invalid.find( buffer ) + buffer.size(), "\"uri\":\"../not-a-vrm.bin\"," );
    CHECK_THROWS( fp3d_vrm::load_model( glb( invalid, binary ) ) );
    invalid = vrm_test_json;
    const std::string count = "\"count\":3";
    invalid.replace( invalid.find( count ), count.size(), "\"count\":9999999999" );
    CHECK_THROWS( fp3d_vrm::load_model( glb( invalid, binary ) ) );
    invalid = vrm_test_json;
    const std::string children = "\"children\":[2,3,6]";
    invalid.replace( invalid.find( children ), children.size(), "\"children\":[2,3,6,0]" );
    CHECK_THROWS( fp3d_vrm::load_model( glb( invalid, binary ) ) );
    invalid = vrm_test_json;
    const std::string roots = R"("scenes":[{"nodes":[0]}])";
    invalid.replace( invalid.find( roots ), roots.size(), R"("scenes":[{"nodes":[0,0]}])" );
    CHECK_THROWS( fp3d_vrm::load_model( glb( invalid, binary ) ) );
    auto truncated = glb( vrm_test_json, binary );
    truncated.pop_back();
    CHECK_THROWS( fp3d_vrm::load_model( truncated ) );
    const float nan = std::numeric_limits<float>::quiet_NaN();
    std::memcpy( binary.data(), &nan, sizeof( nan ) );
    CHECK_THROWS( fp3d_vrm::load_model( glb( vrm_test_json, binary ) ) );
}

TEST_CASE( "PMX and VMD reject finite values beyond model limits", "[fp3d][mmd]" )
{
    constexpr std::uint32_t large_finite_float = 0x4b000000;
    CHECK_NOTHROW( fp3d_mmd::parse( pmx21_fixture() ) );
    CHECK_THROWS( fp3d_mmd::parse( pmx21_fixture( false, large_finite_float ) ) );
    CHECK_NOTHROW( fp3d_mmd::parse_motion( vmd_fixture() ) );
    CHECK_THROWS( fp3d_mmd::parse_motion( vmd_fixture( large_finite_float ) ) );
}

TEST_CASE( "VRM materials keep the primary vertex color when extra layers are present", "[fp3d][vrm]" )
{
    const float vertices[] = { 0, 0, 0, 1, 0, 0, 0, 1, 0 };
    const char colors[] = { char( 255 ), char( 128 ), 0, char( 64 ), 0, 0, 0, 0, 0, 0, 0, 0 };
    std::string binary( reinterpret_cast<const char *>( vertices ), sizeof( vertices ) );
    binary.append( colors, sizeof( colors ) );
    binary.append( sizeof( colors ), char( 255 ) );
    std::string json = vrm_test_json;
    const std::string position = R"("POSITION":0)";
    json.insert( json.find( position ) + position.size(), R"(,"COLOR_0":1,"COLOR_1":2)" );
    const std::string accessor = R"("type":"VEC3"})";
    json.insert( json.find( accessor ) + accessor.size(),
                 R"(,{"bufferView":1,"componentType":5121,"normalized":true,"count":3,"type":"VEC4"},
                 {"bufferView":2,"componentType":5121,"normalized":true,"count":3,"type":"VEC4"})" );
    const std::string view = R"("buffer":0,"byteLength":36})";
    json.insert( json.find( view ) + view.size(),
                 R"(,{"buffer":0,"byteOffset":36,"byteLength":12},{"buffer":0,"byteOffset":48,"byteLength":12})" );
    const std::string buffer = R"("buffers":[{"byteLength":36}])";
    json.replace( json.find( buffer ), buffer.size(), R"("buffers":[{"byteLength":60}])" );
    const auto model = fp3d_vrm::load_model( glb( json, binary ) );
    const auto &color = model.meshes.at( 0 ).primitives.at( 0 ).vertices.at( 0 ).color;
    CHECK( color[0] == 1.f );
    CHECK( color[1] == Approx( 128.f / 255.f ) );
    CHECK( color[2] == 0.f );
    CHECK( color[3] == Approx( 64.f / 255.f ) );
}

TEST_CASE( "VRM 1.0 parses the published pixiv constraint sample", "[.][fp3d][vrm][asset]" )
{
    const char *filename = std::getenv( "CDDA_VRM_TEST_MODEL" );
    REQUIRE( filename );
    const auto file = fs::u8path( filename );
    fp3d_vrm::model_catalog catalog( file.parent_path() );
    REQUIRE( catalog.refresh() );
    const auto model = fp3d_vrm::load_model( catalog.read_model( file.filename().u8string() ) );
    CHECK( model.format == fp3d_vrm::format_version::vrm1 );
    CHECK( model.humanoid.size() >= 15 );
    CHECK_FALSE( model.meshes.empty() );
    CHECK_FALSE( model.skins.empty() );
    CHECK_FALSE( model.images.empty() );
    CHECK_FALSE( model.expressions.empty() );
    CHECK_FALSE( model.constraints.empty() );
}

TEST_CASE( "VRM 0.x normalizes the published Godette model", "[.][fp3d][vrm][asset]" )
{
    const char *filename = std::getenv( "CDDA_VRM_TEST_LEGACY" );
    REQUIRE( filename );
    const auto file = fs::u8path( filename );
    fp3d_vrm::model_catalog catalog( file.parent_path() );
    REQUIRE( catalog.refresh() );
    const auto model = fp3d_vrm::load_model( catalog.read_model( file.filename().u8string() ) );
    CHECK( model.format == fp3d_vrm::format_version::vrm0 );
    CHECK( model.orientation_to_vrm1 == fp3d_vrm::vec4{ 0, 1, 0, 0 } );
    CHECK( model.metadata.name == "Low-Poly Godette" );
    CHECK( model.metadata.license.at( "licenseName" ) == "CC_BY" );
    CHECK( model.humanoid.size() >= 15 );
    CHECK_FALSE( model.meshes.empty() );
    CHECK_FALSE( model.images.empty() );
    CHECK_FALSE( model.skins.empty() );
    REQUIRE( model.gaze );
    CHECK( model.gaze->use_expressions );
    CHECK( model.gaze->head_offset[2] == Approx( -.122f ) );
    CHECK_FALSE( model.gaze->horizontal_outer.curve.empty() );
    CHECK_FALSE( model.expressions.at( "blink" ).morphs.empty() );
    REQUIRE( model.materials.at( 0 ).toon );
    CHECK( model.materials[0].toon->outline == fp3d_vrm::outline_mode::screen );
    CHECK( model.materials[0].toon->outline_width == Approx( .00125f ) );
    REQUIRE_FALSE( model.springs.empty() );
    CHECK( model.springs.front().legacy_leaf );
    CHECK_FALSE( model.colliders.empty() );
    CHECK( model.constraints.empty() );
}

TEST_CASE( "VRM disk cache checks versions, digests and normalized data", "[fp3d][vrm]" )
{
    const auto root = fs::u8path( PATH_INFO::user_dir() ) / "vrm-cache-test";
    REQUIRE( fs::create_directory( root ) );
    const auto cache = root / "cache";
    const auto models = root / "playermodels";
    const float vertices[] = { 0, 0, 0, 1, 0, 0, 0, 1, 0 };
    const auto bytes = glb( vrm_test_json, std::string( reinterpret_cast<const char *>( vertices ),
                            sizeof( vertices ) ) );
    fp3d_vrm::model_catalog catalog( models, cache );
    REQUIRE( catalog.ensure_directory() );
    write_binary( models / "fixture.vrm", bytes );
    REQUIRE( catalog.refresh() );
    REQUIRE( fs::is_regular_file( cache / "index.bin" ) );

    const auto cold = fp3d_vrm::load_cached_model( cache, catalog.read_model( "fixture.vrm" ) );
    CHECK_FALSE( cold.disk_hit );
    const auto file = cache / "models" / ( cold.resource.content_hash + ".bin" );
    REQUIRE( fs::is_regular_file( file ) );
    const auto stored_time = fs::last_write_time( file );
    const auto hot = fp3d_vrm::load_cached_model( cache, bytes );
    REQUIRE( hot.disk_hit );
    CHECK( hot.resource.metadata.name == cold.resource.metadata.name );
    CHECK( hot.resource.springs.at( 0 ).joints.size() == 2 );
    CHECK( hot.resource.meshes.at( 0 ).primitives.at( 0 ).indices ==
           cold.resource.meshes.at( 0 ).primitives.at( 0 ).indices );
    CHECK( fs::last_write_time( file ) == stored_time );

    auto renamed = fp3d_vrm::model_catalog( models, cache );
    REQUIRE( renamed.refresh() );
    CHECK( renamed.entries().size() == 1 );
    fs::rename( models / "fixture.vrm", models / "renamed.vrm" );
    REQUIRE( renamed.refresh() );
    CHECK( renamed.entries().count( "fixture.vrm" ) == 0 );
    CHECK( fp3d_vrm::load_cached_model( cache, renamed.read_model( "renamed.vrm" ) ).disk_hit );

    write_binary( file, "truncated" );
    CHECK_FALSE( fp3d_vrm::load_cached_model( cache, bytes ).disk_hit );
    CHECK( fp3d_vrm::load_cached_model( cache, bytes ).disk_hit );

    std::ifstream recorded( file, std::ios::binary );
    std::string forged{ std::istreambuf_iterator<char>( recorded ), std::istreambuf_iterator<char>() };
    recorded.close();
    constexpr std::size_t prefix_bytes = 12;
    constexpr std::size_t hash_bytes = 64;
    constexpr std::size_t payload_begin = prefix_bytes + 2 * hash_bytes;
    REQUIRE( forged.size() > payload_begin );
    forged[payload_begin] = 127;
    const auto checksum = fp3d_iris::cache_sha256( std::string_view( forged ).substr( payload_begin ) );
    forged.replace( prefix_bytes + hash_bytes, hash_bytes, checksum );
    write_binary( file, forged );
    CHECK_FALSE( fp3d_vrm::load_cached_model( cache, bytes ).disk_hit );
    CHECK( fp3d_vrm::load_cached_model( cache, bytes ).disk_hit );

    CHECK_FALSE( fp3d_vrm::load_cached_model( {}, bytes ).disk_hit );
    REQUIRE( fs::remove( models / "renamed.vrm" ) );
    REQUIRE( fs::remove( file ) );
    REQUIRE( fs::remove( cache / "models" ) );
    REQUIRE( fs::remove( cache / "index.bin" ) );
    REQUIRE( fs::remove( models ) );
    REQUIRE( fs::remove( cache ) );
    REQUIRE( fs::remove( root ) );
}

TEST_CASE( "PMX decoded cache validates the source header and retains the runtime model", "[fp3d][vrm]" )
{
    const auto cache = fs::u8path( PATH_INFO::user_dir() ) / "pmx-decoded-cache-test";
    const auto bytes = pmx21_fixture( true );
    const auto digest = fp3d_iris::cache_sha256( bytes );
    {
        const auto cold = fp3d_vrm::load_cached_pmx( cache, bytes, digest );
        CHECK_FALSE( cold.disk_hit );
        CHECK_FALSE( cold.memory_hit );
        CHECK( cold.resource.info.pmx21 );
        CHECK( cold.resource.vertices == 3 );
        CHECK( cold.resource.bones == 2 );
        const auto shared = fp3d_vrm::load_cached_pmx( cache, bytes, digest );
        CHECK( shared.memory_hit );
        CHECK( shared.resource.pmx == cold.resource.pmx );
    }
    {
        const auto warm = fp3d_vrm::load_cached_pmx( cache, bytes, digest );
        CHECK( warm.disk_hit );
        CHECK_FALSE( warm.memory_hit );
        CHECK( warm.resource.texture_paths == std::vector<std::string>{ "textures\\one.bmp" } );
        const auto rig = fp3d_mmd::describe_rig( *warm.resource.pmx );
        CHECK( rig.soft_vertices == std::vector<std::uint32_t>{ 0, 1, 2 } );
        CHECK( rig.expressions[0].has_value() );
    }

    const auto file = fs::directory_iterator( cache / "models" )->path();
    std::string forged;
    {
        std::ifstream input( file, std::ios::binary );
        forged.assign( std::istreambuf_iterator<char>( input ), {} );
    }
    constexpr std::size_t payload = 8 + 4 + 2 * 64;
    REQUIRE( forged.size() > payload + 1 );
    forged[payload + 1] = '\2';
    forged.replace( payload - 64, 64,
                    fp3d_iris::cache_sha256( std::string_view( forged ).substr( payload ) ) );
    write_binary( file, forged );
    {
        const auto rebuilt = fp3d_vrm::load_cached_pmx( cache, bytes, digest );
        CHECK_FALSE( rebuilt.disk_hit );
        CHECK( rebuilt.resource.vertices == 3 );
    }
    CHECK( fp3d_vrm::load_cached_pmx( cache, bytes, digest ).disk_hit );
    CHECK( fp3d_vrm::manage_disk_cache( cache, fp3d_vrm::cache_operation::clear ).bytes == 0 );
    REQUIRE( fs::remove( cache / "models" ) );
    REQUIRE( fs::remove( cache ) );
}

TEST_CASE( "PMX rig cache rejects skeleton mismatches and rebuilds", "[fp3d][vrm]" )
{
    const auto cache = fs::u8path( PATH_INFO::user_dir() ) / "pmx-rig-cache-test";
    const auto bytes = pmx21_fixture( true );
    const auto digest = fp3d_iris::cache_sha256( bytes );
    const auto source = fp3d_mmd::parse( bytes );
    bool hit = false;
    const auto cold = fp3d_vrm::load_cached_pmx_rig( cache, *source.pmx, digest, hit );
    CHECK_FALSE( hit );
    REQUIRE( cold.bones.size() > 0 );
    CHECK( cold.physics_available );
    const auto warm = fp3d_vrm::load_cached_pmx_rig( cache, *source.pmx, digest, hit );
    CHECK( hit );
    CHECK( warm.soft_vertices == cold.soft_vertices );
    CHECK( warm.humanoid == cold.humanoid );

    const auto file = fs::directory_iterator( cache / "models" )->path();
    std::string forged;
    {
        std::ifstream input( file, std::ios::binary );
        forged.assign( std::istreambuf_iterator<char>( input ), {} );
    }
    constexpr std::size_t payload = 8 + 4 + 2 * 64;
    constexpr std::size_t first_bone_name = payload + 2 * sizeof( std::uint32_t );
    REQUIRE_FALSE( cold.bones.front().name.empty() );
    REQUIRE( forged.size() > first_bone_name );
    forged[first_bone_name] ^= 1;
    forged.replace( payload - 64, 64,
                    fp3d_iris::cache_sha256( std::string_view( forged ).substr( payload ) ) );
    write_binary( file, forged );
    const auto rebuilt = fp3d_vrm::load_cached_pmx_rig( cache, *source.pmx, digest, hit );
    CHECK_FALSE( hit );
    CHECK( rebuilt.bones.front().name == cold.bones.front().name );
    fp3d_vrm::load_cached_pmx_rig( cache, *source.pmx, digest, hit );
    CHECK( hit );
    CHECK( fp3d_vrm::manage_disk_cache( cache, fp3d_vrm::cache_operation::clear ).bytes == 0 );
    REQUIRE( fs::remove( cache / "models" ) );
    REQUIRE( fs::remove( cache ) );
}

TEST_CASE( "PMX mesh cache preserves triangle winding and source vertices", "[fp3d][vrm]" )
{
    const auto cache = fs::u8path( PATH_INFO::user_dir() ) / "pmx-mesh-cache-test";
    const auto bytes = pmx21_fixture( true );
    const auto digest = fp3d_iris::cache_sha256( bytes );
    const auto source = fp3d_mmd::parse( bytes );
    bool hit = false;
    const auto cold = fp3d_vrm::load_cached_pmx_topology( cache, *source.pmx, digest, hit );
    CHECK_FALSE( hit );
    REQUIRE( cold.size() == 1 );
    CHECK( cold.front().source_vertices == std::vector<std::uint32_t>{ 0, 2, 1 } );
    CHECK( cold.front().indices == std::vector<std::uint32_t>{ 0, 1, 2 } );
    fp3d_vrm::load_cached_pmx_topology( cache, *source.pmx, digest, hit );
    CHECK( hit );

    const auto file = fs::directory_iterator( cache / "models" )->path();
    std::string forged;
    {
        std::ifstream input( file, std::ios::binary );
        forged.assign( std::istreambuf_iterator<char>( input ), {} );
    }
    constexpr std::size_t payload = 8 + 4 + 2 * 64;
    constexpr std::size_t first_source_vertex = payload + 2 * sizeof( std::uint32_t );
    REQUIRE( forged.size() > first_source_vertex );
    forged[first_source_vertex] = '\1';
    forged.replace( payload - 64, 64,
                    fp3d_iris::cache_sha256( std::string_view( forged ).substr( payload ) ) );
    write_binary( file, forged );
    const auto rebuilt = fp3d_vrm::load_cached_pmx_topology( cache, *source.pmx, digest, hit );
    CHECK_FALSE( hit );
    REQUIRE( rebuilt.size() == 1 );
    CHECK( rebuilt.front().source_vertices == cold.front().source_vertices );
    CHECK( rebuilt.front().indices == cold.front().indices );
    fp3d_vrm::load_cached_pmx_topology( cache, *source.pmx, digest, hit );
    CHECK( hit );
    CHECK( fp3d_vrm::manage_disk_cache( cache, fp3d_vrm::cache_operation::clear ).bytes == 0 );
    REQUIRE( fs::remove( cache / "models" ) );
    REQUIRE( fs::remove( cache ) );
}

TEST_CASE( "Player media cache recovers thumbnails and VMD records", "[fp3d][vrm]" )
{
    const auto root = fs::u8path( PATH_INFO::user_dir() ) / "player-media-cache-test";
    const auto cache = root / "cache";
    const auto models = root / "playermodels";
    REQUIRE( fs::create_directory( root ) );
    fp3d_vrm::model_catalog catalog( models, cache );
    REQUIRE( catalog.ensure_directory() );
    write_binary( models / "fixture.vrm", glb( R"({"extensions":{"VRMC_vrm":{
      "specVersion":"1.0","humanoid":{},"meta":{"thumbnailImage":0}}},
      "images":[{"mimeType":"image/png","bufferView":0}],
      "bufferViews":[{"buffer":0,"byteLength":4}]})", "THMB" ) );
    REQUIRE( catalog.refresh() );
    REQUIRE( catalog.read_thumbnail( "fixture.vrm" ) == "THMB" );
    const auto thumbnail = fs::directory_iterator( cache / "thumbnails" )->path();
    const auto thumbnail_time = fs::last_write_time( thumbnail );
    CHECK( catalog.read_thumbnail( "fixture.vrm" ) == "THMB" );
    CHECK( fs::last_write_time( thumbnail ) == thumbnail_time );
    write_binary( thumbnail, "truncated" );
    CHECK( catalog.read_thumbnail( "fixture.vrm" ) == "THMB" );
    CHECK( fs::file_size( thumbnail ) > 9 );

    const auto vmd = vmd_fixture();
    const auto digest = fp3d_iris::cache_sha256( vmd );
    const auto cold = fp3d_vrm::load_cached_vmd( cache, vmd, digest );
    const auto motion = cache / "motions" / ( digest + ".bin" );
    REQUIRE( fs::is_regular_file( motion ) );
    const auto motion_time = fs::last_write_time( motion );
    CHECK( fp3d_vrm::load_cached_vmd( cache, vmd, digest ).duration == cold.duration );
    CHECK( fs::last_write_time( motion ) == motion_time );
    write_binary( motion, "truncated" );
    CHECK( fp3d_vrm::load_cached_vmd( cache, vmd, digest ).duration == cold.duration );
    CHECK( fs::file_size( motion ) > 9 );

    REQUIRE( fs::remove( motion ) );
    REQUIRE( fs::remove( thumbnail ) );
    REQUIRE( fs::remove( cache / "index.bin" ) );
    REQUIRE( fs::remove( models / "fixture.vrm" ) );
    REQUIRE( fs::remove( cache / "motions" ) );
    REQUIRE( fs::remove( cache / "thumbnails" ) );
    REQUIRE( fs::remove( models ) );
    REQUIRE( fs::remove( cache ) );
    REQUIRE( fs::remove( root ) );
}

TEST_CASE( "Player cache limits and clearing apply only to derived records", "[fp3d][vrm]" )
{
    using fp3d_vrm::cache_operation;
    const auto root = fs::u8path( PATH_INFO::user_dir() ) / "player-cache-limit-test";
    const auto cache = root / "cache";
    const auto models = root / "playermodels";
    REQUIRE( fs::create_directories( cache / "models" ) );
    REQUIRE( fs::create_directories( cache / "textures" ) );
    REQUIRE( fs::create_directories( models ) );
    const auto mesh = cache / "models" / ( std::string( 64, 'a' ) + ".bin" );
    const auto texture = cache / "textures" / ( std::string( 64, 'b' ) + ".bin" );
    const auto unrelated = cache / "models" / fs::u8path( "备份.vrm" );
    const auto original = models / "original.vrm";
    write_binary( mesh, std::string( 128, 'm' ) );
    write_binary( texture, std::string( 128, 't' ) );
    write_binary( unrelated, "unrelated" );
    write_binary( original, "original" );
    write_binary( cache / "index.bin", std::string( 16, 'i' ) );
    const auto usage = fp3d_vrm::manage_disk_cache( cache, cache_operation::inspect );
    CHECK( usage.categories[0] == 16 );
    CHECK( usage.categories[1] == 128 );
    CHECK( usage.categories[2] == 128 );
    CHECK( usage.bytes == 272 );
    const auto trimmed = fp3d_vrm::manage_disk_cache( cache, cache_operation::trim, 144 );
    CHECK( trimmed.bytes <= 144 );
    CHECK( trimmed.bytes == fp3d_vrm::manage_disk_cache( cache, cache_operation::inspect ).bytes );
    CHECK( fp3d_vrm::manage_disk_cache( cache, cache_operation::clear ).bytes == 0 );
    CHECK_FALSE( fs::exists( mesh ) );
    CHECK_FALSE( fs::exists( texture ) );
    CHECK_FALSE( fs::exists( cache / "index.bin" ) );
    CHECK( fs::file_size( unrelated ) == 9 );
    CHECK( fs::file_size( original ) == 8 );
    REQUIRE( fs::remove( unrelated ) );
    REQUIRE( fs::remove( original ) );
    REQUIRE( fs::remove( cache / "models" ) );
    REQUIRE( fs::remove( cache / "textures" ) );
    REQUIRE( fs::remove( cache ) );
    REQUIRE( fs::remove( models ) );
    REQUIRE( fs::remove( root ) );
}

TEST_CASE( "VRM cache reloads both published model fixtures", "[.][fp3d][vrm][asset]" )
{
    using clock = std::chrono::steady_clock;
    const auto cache = fs::u8path( PATH_INFO::user_dir() ) / "public-model-cache";
    for( const char *variable : { "CDDA_VRM_TEST_MODEL", "CDDA_VRM_TEST_LEGACY" } ) {
        const char *filename = std::getenv( variable );
        REQUIRE( filename );
        const auto path = fs::u8path( filename );
        fp3d_vrm::model_catalog catalog( path.parent_path() );
        REQUIRE( catalog.refresh() );
        const auto source = catalog.read_model( path.filename().u8string() );
        const auto start = clock::now();
        const auto cold = fp3d_vrm::load_cached_model( cache, source );
        const auto written = clock::now();
        REQUIRE_FALSE( cold.disk_hit );
        const auto hot = fp3d_vrm::load_cached_model( cache, source );
        const auto restored = clock::now();
        REQUIRE( hot.disk_hit );
        CHECK( hot.resource.content_hash == cold.resource.content_hash );
        CHECK( hot.resource.images.at( 0 ).rgba == cold.resource.images.at( 0 ).rgba );
        CHECK( hot.resource.humanoid == cold.resource.humanoid );
        CHECK( hot.resource.springs.size() == cold.resource.springs.size() );
        CHECK( hot.resource.constraints.size() == cold.resource.constraints.size() );
        const auto file = cache / "models" / ( cold.resource.content_hash + ".bin" );
        std::cout << "VRM disk cache " << path.filename().u8string() << ", cold_ms="
                  << std::chrono::duration<double, std::milli>( written - start ).count()
                  << ", hot_ms=" << std::chrono::duration<double, std::milli>( restored - written ).count()
                  << ", disk_bytes=" << fs::file_size( file ) << '\n';
        REQUIRE( fs::remove( file ) );
    }
    REQUIRE( fs::remove( cache / "models" ) );
    REQUIRE( fs::remove( cache ) );
}

TEST_CASE( "VRM retarget disk cache tracks skeleton and animation changes", "[.][fp3d][vrm][asset]" )
{
    using namespace fp3d_vrm;
    const auto read_asset = []( const char *variable ) {
        const char *path = std::getenv( variable );
        REQUIRE( path );
        std::ifstream stream( fs::u8path( path ), std::ios::binary );
        REQUIRE( stream );
        return std::string( std::istreambuf_iterator<char>( stream ), {} );
    };
    auto target = load_model( read_asset( "CDDA_VRM_TEST_LEGACY" ) );
    auto animations = load_player_animations( read_asset( "CDDA_VRM_TEST_ANIMATIONS" ) );
    const auto root = fs::u8path( PATH_INFO::user_dir() ) / "retarget-cache-test";
    const auto entries = root / "retargeted";
    const auto cold = load_cached_animations( root, target, animations );
    REQUIRE_FALSE( cold.disk_hit );
    REQUIRE( fs::is_directory( entries ) );
    const auto file = fs::directory_iterator( entries )->path();
    CHECK( fs::file_size( file ) < 1024 * 1024 );
    const auto stored_time = fs::last_write_time( file );
    target.materials.front().alpha_cutoff = .3f;
    target.content_hash.assign( 64, '1' );
    const auto hot = load_cached_animations( root, target, animations );
    REQUIRE( hot.disk_hit );
    REQUIRE( hot.resource.nodes == cold.resource.nodes );
    CHECK( hot.resource.clips.front().frames.front().rotations == cold.resource.clips.front().frames.front().rotations );
    CHECK( fs::last_write_time( file ) == stored_time );

    auto changed_pose = target;
    changed_pose.nodes[cold.resource.hips].rest_transform.translation[1] += .02f;
    CHECK_FALSE( load_cached_animations( root, changed_pose, animations ).disk_hit );
    CHECK( load_cached_animations( root, changed_pose, animations ).disk_hit );
    auto new_version = animations;
    new_version.content_hash.assign( 64, '2' );
    CHECK_FALSE( load_cached_animations( root, target, new_version ).disk_hit );
    CHECK( load_cached_animations( root, target, new_version ).disk_hit );
    CHECK( fs::last_write_time( file ) == stored_time );

    std::ifstream recorded( file, std::ios::binary );
    std::string invalid( std::istreambuf_iterator<char>( recorded ), {} );
    recorded.close();
    constexpr std::size_t prefix_bytes = 12;
    constexpr std::size_t digest_bytes = 64;
    constexpr std::size_t payload_begin = prefix_bytes + 2 * digest_bytes;
    REQUIRE( invalid.size() > payload_begin );
    invalid[payload_begin] ^= static_cast<char>( 0x80 );
    invalid.replace( prefix_bytes + digest_bytes, digest_bytes,
                     fp3d_iris::cache_sha256( std::string_view( invalid ).substr( payload_begin ) ) );
    write_binary( file, invalid );
    CHECK_FALSE( load_cached_animations( root, target, animations ).disk_hit );
    CHECK( load_cached_animations( root, target, animations ).disk_hit );

    write_binary( file, "truncated" );
    CHECK_FALSE( load_cached_animations( root, target, animations ).disk_hit );
    CHECK( load_cached_animations( root, target, animations ).disk_hit );
    CHECK_FALSE( load_cached_animations( {}, target, animations ).disk_hit );
    for( const auto &entry : fs::directory_iterator( entries ) ) {
        REQUIRE( fs::remove( entry.path() ) );
    }
    REQUIRE( fs::remove( entries ) );
    REQUIRE( fs::remove( root ) );
}

TEST_CASE( "Local PMX model keeps upright actions above its pelvis", "[.][fp3d][mmd_upright_asset]" )
{
    using namespace fp3d_vrm;
    const char *root = std::getenv( "CDDA_PMX_UPRIGHT_ROOT" );
    const char *animations = std::getenv( "CDDA_VRM_TEST_ANIMATIONS" );
    REQUIRE( root );
    REQUIRE( animations );
    model_catalog catalog( fs::u8path( root ) );
    catalog.refresh();
    std::ifstream stream( fs::u8path( animations ), std::ios::binary );
    REQUIRE( stream );
    const auto actions = load_player_animations( std::string( std::istreambuf_iterator<char>( stream ), {} ) );
    unsigned exercised = 0;
    for( const auto &[id, entry] : catalog.entries() ) {
        if( entry.format != format_version::pmx20 && entry.format != format_version::pmx21 ) {
            continue;
        }
        CAPTURE( id );
        REQUIRE( entry.error.empty() );
        const auto model = fp3d_player_model::load_pmx_model( catalog, id );
        const auto bank = std::make_shared<const retargeted_animations>(
                              retarget_player_animations( *model, actions ) );
        fp3d_player_model::mmd_action_player player( model, bank, {} );
        const auto y = [&]( const fp3d_mmd::rig_pose &pose, std::string_view role ) {
            const auto node = model->humanoid.find( role );
            REQUIRE( node != model->humanoid.end() );
            const auto &bone = pose.bones.at( node->second );
            const auto point = rotate_vector( bone.rotation, model->pmx_rig->bones.at( node->second ).position );
            return ( point[1] + bone.translation[1] ) * model->pmx_rig->meters_per_unit;
        };
        fp3d_mmd::pose_evaluator rest( model->pmx, model->pmx_rig );
        const auto &bind = rest.evaluate( 0.f );
        const auto reference = y( bind, "head" ) - y( bind, "hips" );
        REQUIRE( reference > .15f );
        for( const auto action : { player_action::idle, player_action::walk, player_action::run } ) {
            for( const float fraction : { 0.f, .25f, .5f, .75f } ) {
                const auto &pose = player.evaluate( animation_sample{ action, player.duration( action ) * fraction } );
                CAPTURE( action, fraction );
                CHECK( y( pose, "head" ) - y( pose, "hips" ) >= reference * .55f );
                const float foot_ratio = action == player_action::run ? .50f : .65f;
                for( const auto *foot : { "leftFoot", "rightFoot" } ) {
                    const float resting_span = y( bind, "head" ) - y( bind, foot );
                    CHECK( y( pose, "head" ) - y( pose, foot ) > resting_span * foot_ratio );
                }
            }
        }
        ++exercised;
    }
    CHECK( exercised > 0 );
}

TEST_CASE( "The bundled avatar is the default without overriding explicit sprite selection",
           "[.][fp3d][default_avatar]" )
{
    const char *mode = std::getenv( "CDDA_TEST_DEFAULT_AVATAR" );
    REQUIRE( mode );
    REQUIRE( ( std::string_view( mode ) == "installed" || std::string_view( mode ) == "missing" ) );
    const std::string expected = std::string_view( mode ) == "installed" ? "DeepSeek/DeepSeek.vrm" : "";
    CHECK( fp3d_vrm::default_game_model_selection() == expected );
    auto &option = get_options().get_option( "FP3D_PLAYER_VRM" );
    const auto prior = get_option<std::string>( "FP3D_PLAYER_VRM" );
    on_out_of_scope restore( [&] { option.setValue( prior ); } );
    CHECK( option.getDefaultValue() == expected );
    option.setValue( "" );
    CHECK( get_option<std::string>( "FP3D_PLAYER_VRM" ).empty() );
    option.setValue( option.getDefaultValue() );
    CHECK( get_option<std::string>( "FP3D_PLAYER_VRM" ) == expected );
}
