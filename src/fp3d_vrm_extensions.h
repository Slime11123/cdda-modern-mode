#pragma once
#ifndef CATA_SRC_FP3D_VRM_EXTENSIONS_H
#define CATA_SRC_FP3D_VRM_EXTENSIONS_H

class JsonObject;

namespace fp3d_vrm
{

struct model;
void read_vrm1_extensions( model &result, const JsonObject &document );
void read_vrm0_extensions( model &result, const JsonObject &document );
void validate_humanoid( const model &result );

} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_EXTENSIONS_H
