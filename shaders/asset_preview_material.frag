#version 450
#extension GL_GOOGLE_include_directive : require
// Formal material evaluation, fixed environment, no Scene shadows/local lights.
#define SENTWIN_MATERIAL_PREVIEW
#include "material_surface.glsl"
