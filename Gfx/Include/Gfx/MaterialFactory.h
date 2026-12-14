#pragma once

#include <memory>

namespace alm::gfx
{
	class DeviceManager;
	struct Material;
	class MaterialInstance;
};

namespace alm::gfx
{

class MaterialFactory
{
public:

	MaterialFactory();

	std::shared_ptr<MaterialInstance> GetMaterialInstance();

private:
};

} // namespace st::gfx