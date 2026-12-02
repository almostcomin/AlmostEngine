#pragma once
#include <vector>
#include <string>
#include "Gfx/Transform.h"
#include "Core/Common.h"
#include "Core/Memory.h"
#include "Core/Math/aabox.h"
#include "Core/Math.h"
#include "Gfx/SceneFlags.h"

namespace alm::gfx
{
	class SceneGraph;
	class SceneGraphLeaf;
}

namespace alm::gfx
{

class SceneGraphNode : public alm::enable_weak_from_this<SceneGraphNode>, private alm::noncopyable_nonmovable
{
	friend class SceneGraph;
	friend class SceneGraphLeaf;

public:

	enum class DirtyFlags : uint32_t
	{
		None = 0,
		LocalTransform = 0x01,	// Local transoform has changed
		Leaf = 0x02,			// Leaf has changed
		Subgraph = 0x04,		// Subgraph has changed (local transform, leaf attached i.e.)

		All = (LocalTransform | Leaf | Subgraph)
	};

public:

	SceneGraphNode(const std::string& name = {});
	~SceneGraphNode();

	void SetName(const char* name) { m_Name = name; }

	alm::weak<SceneGraphNode> AddChild(alm::unique<SceneGraphNode>&& child);
	alm::unique<SceneGraphNode> RemoveChild(const alm::weak<SceneGraphNode>& child);

	alm::weak<SceneGraphLeaf> SetLeaf(alm::unique<SceneGraphLeaf>&& leaf);
	void RemoveLeaf();

	template<class T>
	alm::weak<T> SetLeaf(alm::unique<T>&& leaf)
	{
		alm::unique<SceneGraphLeaf> baseLeaf = std::move(leaf);
		auto weak_ptr = SetLeaf(std::move(baseLeaf));
		return alm::static_pointer_cast<T>(weak_ptr);
	}

	void SetLocalTransform(const Transform& t);

	size_t GetChildrenCount() const { return m_Children.size(); }
	alm::weak<alm::gfx::SceneGraphNode> GetChild(size_t idx) const;
	alm::gfx::SceneGraphNode* GetParent() const;

	bool HasLeaf() const { return m_Leaf; }
	alm::weak<SceneGraphLeaf> GetLeaf() const { return m_Leaf.get_weak(); }

	const Transform& GetLocalTransform() const { return m_LocalTransform; }
	const float4x4& GetWorldTransform() const { return m_WorldMatrix; }
	const float3& GetWorldPosition() const;
	
	bool IsWorldTransformDirty() const;

	bool HasBounds(SceneContentType type) const;
	const alm::aabox3f& GetWorldBounds(SceneContentType type) const;

	bool Test(SceneContentType boundsType, std::span<const plane3f> planes) const;

	SceneGraph* GetSceneGraph() { return m_Graph; }
	SceneContentFlags GetContentFlags() const { return m_ContentFlags; }
	const std::string& GetName() const { return m_Name; }

private:

	void PropagateDirtyFlags(DirtyFlags flags);

private:

	SceneGraph* m_Graph;
	SceneGraphNode* m_Parent;
	std::vector<alm::unique<SceneGraphNode>> m_Children;
	alm::unique<SceneGraphLeaf> m_Leaf;

	Transform m_LocalTransform;
	float4x4 m_WorldMatrix;

	std::array<alm::aabox3f, (int)SceneContentType::_Size> m_WorldBounds;

	SceneContentFlags m_ContentFlags; // This leaf content flags plus children content flags

	DirtyFlags m_DirtyFlags;
	std::string m_Name;
};

ALM_ENUM_CLASS_FLAG_OPERATORS(SceneGraphNode::DirtyFlags);

} // namespace st::gfx