#pragma once

// Shader metadata directives consumed by ShaderFactory at load time (they are never
// executed by the compiler). Every shader must include this file before any
// ALM_REQUIRE_* directive; directives must start their line, commented ones are ignored.
#define ALM_REQUIRE_VARIANT(...)
#define ALM_REQUIRE_SM(...)

#include "Interop/RenderResources.h"
#include "BindlessRS.hlsli"
