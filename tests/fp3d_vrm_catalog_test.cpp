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

#include "fp3d_iris_layout.h"
#include "fp3d_vrm_cache.h"
#include "fp3d_vrm_catalog.h"
#include "fp3d_vrm_loader.h"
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
    auto truncated = glb( vrm_test_json, binary );
    truncated.pop_back();
    CHECK_THROWS( fp3d_vrm::load_model( truncated ) );
    const float nan = std::numeric_limits<float>::quiet_NaN();
    std::memcpy( binary.data(), &nan, sizeof( nan ) );
    CHECK_THROWS( fp3d_vrm::load_model( glb( vrm_test_json, binary ) ) );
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
