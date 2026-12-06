#include "fp3d_iris_model_receivers.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include "cata_catch.h"

TEST_CASE( "iris_vehicle_receiver_spans_preserve_mesh_order", "[fp3d][iris][vehicle]" )
{
    fp3d_geometry::mesh mesh;
    const auto triangle = [&]( float x ) {
        const auto first = static_cast<std::uint32_t>( mesh.vertices.size() );
        mesh.vertices.push_back( { { x, 0.f, .1f } } );
        mesh.vertices.push_back( { { x + .2f, 0.f, .1f } } );
        mesh.vertices.push_back( { { x, 0.f, .5f } } );
        mesh.indices.insert( mesh.indices.end(), { first, first + 1, first + 2 } );
    };
    triangle( .1f );
    triangle( -.9f );
    triangle( -.8f );
    triangle( 4.1f );
    triangle( -.9f );
    const auto result = fp3d_iris::partition_receiver_triangles( mesh, 3, 12 );
    REQUIRE( result.size == 3 );
    CHECK( result.spans[0].first_index == 3 );
    CHECK( result.spans[0].index_count == 6 );
    CHECK( result.spans[0].column[0] == -1 );
    CHECK( result.spans[1].first_index == 9 );
    CHECK( result.spans[1].column[0] == 4 );
    CHECK( result.spans[2].first_index == 12 );
    CHECK( result.spans[2].column[0] == -1 );
    for( int i = 0; i < 12; ++i ) {
        triangle( i % 2 == 0 ? .1f : 1.1f );
    }
    CHECK( fp3d_iris::partition_receiver_triangles( mesh, 15, 36 ).size == 0 );
    CHECK( fp3d_iris::partition_receiver_triangles( mesh, 15, 37 ).size == 0 );
}
TEST_CASE( "iris_player_receivers_blend_channels_without_leaking_through_corners",
           "[fp3d][iris][player]" )
{
    using fp3d_iris::avatar_receiver_weights;
    using fp3d_iris::blend_avatar_receiver;
    const std::array<std::uint32_t, 4> lights{ 0x0fu, 0xf0u, 0x30u, 0xc0u };
    CHECK( blend_avatar_receiver( avatar_receiver_weights( -.5f, 0.f, true, false, true ),
                                  lights ) == 0x88u );
    CHECK( blend_avatar_receiver( avatar_receiver_weights( -.5f, 0.f, false, false, true ),
                                  lights ) == 0x0fu );
    CHECK( blend_avatar_receiver( avatar_receiver_weights( -.5f, -.5f, true, true, false ),
                                  lights ) == 0x58u );
    CHECK( blend_avatar_receiver( avatar_receiver_weights( -1.f, -1.f, true, true, true ),
                                  lights ) == 0xc0u );
}
#endif
