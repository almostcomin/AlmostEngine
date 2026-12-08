#pragma once

#include "Core/Common.h"

namespace alm::gfx
{

class LoadedTexture : private alm::noncopyable_nonmovable
{
	friend class TextureCache;

public:

	enum TextureState
	{
		Unloaded,
		Loading,
		Ready
	};

	rhi::TextureOwner Texture;
	std::string ID;
	std::string SourcePath;
	TextureState State = TextureState::Unloaded;

	bool IsValid() const { return Texture && State == TextureState::Ready; }

private:

	LoadedTexture() = default;
	~LoadedTexture()
	{
		Texture.reset();
	}
};

} // namespace st::gfx