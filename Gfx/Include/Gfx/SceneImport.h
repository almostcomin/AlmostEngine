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

std::expected<alm::unique<SceneGraphNode>, std::string>
ImportGlTF(const char* path, alm::gfx::DeviceManager* device);

std::expected<alm::unique<SceneGraphNode>, std::string>
ImportFBX(const char* path, alm::gfx::DeviceManager* device);

}