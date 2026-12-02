#pragma once
#ifndef CATA_SRC_FP3D_IRIS_MATERIAL_ROUTE_H
#define CATA_SRC_FP3D_IRIS_MATERIAL_ROUTE_H
#include <string_view>
namespace fp3d_iris
{
enum class material_class : unsigned char {
    opaque, cutout, translucent, emissive, particle, water, glass, weather, presentation, count
};
enum class material_route : unsigned char {
    pack_opaque, pack_water, pack_weather, native_lit, native_emissive, presentation, count
};
struct material_capabilities {
    bool opaque_program = false;
    bool water_program = false;
    bool weather_program = false;
};
constexpr material_route route_material( material_class material, material_capabilities caps )
{
    // Capabilities describe actual eligible draws, not just compiled programs.
    if( caps.water_program ) { return material_route::pack_water; }
    if( caps.weather_program ) { return material_route::pack_weather; }
    if( caps.opaque_program ) { return material_route::pack_opaque; }
    if( material == material_class::presentation ) { return material_route::presentation; }
    if( material == material_class::emissive ) { return material_route::native_emissive; }
    return material_route::native_lit;
}
constexpr std::string_view material_class_name( material_class value )
{
    constexpr std::string_view names[] = { "opaque", "cutout", "translucent", "emissive",
        "particle", "water", "glass", "weather", "presentation" };
    return value < material_class::count ? names[static_cast<unsigned>( value )] : "unknown";
}
} // namespace fp3d_iris
#endif
