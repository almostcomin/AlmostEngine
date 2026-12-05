#pragma once

#include <expected>
#include <string>
#include "Core/Memory.h"

namespace alm::gfx
{
	class SceneGraphNode;
	class DeviceManager;
};

namespace alm::gfx
{

struct ImportFBXParams
{
	float DefaultEmissiveIntensityNits = 1000.f;
};

std::expected<alm::unique<SceneGraphNode>, std::string>
ImportGlTF(const char* path, alm::gfx::DeviceManager* device);

std::expected<alm::unique<SceneGraphNode>, std::string>
ImportFBX(const char* path, alm::gfx::DeviceManager* device, const ImportFBXParams& importParams = {});

}