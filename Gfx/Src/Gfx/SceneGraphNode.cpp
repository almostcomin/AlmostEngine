#include "Gfx/GfxPCH.h"
#include "Gfx/SceneGraphNode.h"
#include "Gfx/SceneGraphLeaf.h"
#include "Gfx/SceneGraph.h"

alm::gfx::SceneGraphNode::SceneGraphNode(const std::string& name) :
	m_Graph{ nullptr },
	m_Parent{ nullptr },
	m_WorldMatrix{ 1.f },
	m_ContentFlags{ SceneContentFlags::None },
	m_DirtyFlags{ DirtyFlags::None },
	m_Name{ name.empty() ? "<noname>" : name }
{
	m_WorldBounds.fill(alm::aabox3f::InitEmpty);
}

alm::gfx::SceneGraphNode::~SceneGraphNode()
{}

alm::weak<alm::gfx::SceneGraphNode> alm::gfx::SceneGraphNode::AddChild(alm::unique<SceneGraphNode>&& child)
{
	assert(!child->m_Graph);
	assert(!child->m_Parent);

	SceneGraphNode* pchild = child.get();
	m_Children.push_back(std::move(child));

	pchild->m_Parent = this;
	if (m_Graph)
	{
		m_Graph->OnNodeAttached(pchild);
	}

	return pchild->weak_from_this();
}

alm::unique<alm::gfx::SceneGraphNode> alm::gfx::SceneGraphNode::RemoveChild(const alm::weak<SceneGraphNode>& child)
{
	assert(child->m_Parent == this);
	auto it = std::ranges::find_if(m_Children, [&child](auto& node)
		{ return  node.get() == child.get(); });
	assert(it != m_Children.end());

	alm::unique<SceneGraphNode> ochild = std::move(*it);
	child->m_Parent = nullptr;
	fast_erase(m_Children, it);

	if (child->m_Graph)
	{
		child->m_Graph->OnNodeDettached(ochild.get());
	}

	return ochild;
}

alm::weak<alm::gfx::SceneGraphLeaf> alm::gfx::SceneGraphNode::SetLeaf(alm::unique<SceneGraphLeaf>&& leaf)
{ 
	if (m_Leaf)
	{
		m_Leaf->m_Node.reset();
		if (m_Graph)
			m_Graph->UnregisterLeaf(m_Leaf.get());
	}

	m_Leaf = std::move(leaf); 
	m_Leaf->m_Node = weak_from_this();
	if (m_Graph)
		m_Graph->RegisterLeaf(m_Leaf.get());

	m_DirtyFlags |= DirtyFlags::Leaf;
	PropagateDirtyFlags(DirtyFlags::Subgraph);

	return m_Leaf.get_weak();
}

void alm::gfx::SceneGraphNode::RemoveLeaf()
{
	if (m_Leaf)
	{
		m_Leaf->m_Node.reset();
		if (m_Graph)
			m_Graph->UnregisterLeaf(m_Leaf.get());

		m_DirtyFlags |= DirtyFlags::Leaf;
		PropagateDirtyFlags(DirtyFlags::Subgraph);
	}
}

alm::weak<alm::gfx::SceneGraphNode> alm::gfx::SceneGraphNode::GetChild(size_t idx) const
{
	return idx < m_Children.size() ? m_Children[idx].get_weak() : alm::weak<alm::gfx::SceneGraphNode>{};
}

alm::gfx::SceneGraphNode* alm::gfx::SceneGraphNode::GetParent() const
{
	return m_Parent;
}

void alm::gfx::SceneGraphNode::SetLocalTransform(const Transform& t)
{
	m_LocalTransform = t;
	m_DirtyFlags |= DirtyFlags::LocalTransform;
	PropagateDirtyFlags(DirtyFlags::Subgraph);
}

const float3& alm::gfx::SceneGraphNode::GetWorldPosition() const
{
	// Column major matrix
	return *(float3*)&m_WorldMatrix[3];
}

bool alm::gfx::SceneGraphNode::IsWorldTransformDirty() const
{
	bool dirty = has_any_flag(m_DirtyFlags, DirtyFlags::LocalTransform);
	const alm::gfx::SceneGraphNode* parent = m_Parent;
	while (!dirty && parent)
	{
		dirty = has_any_flag(parent->m_DirtyFlags, DirtyFlags::LocalTransform);
		parent = parent->m_Parent;
	}
	
	return dirty;
}

bool alm::gfx::SceneGraphNode::HasBounds(SceneContentType type) const
{
	assert(HasBoundsCategory(type));
	return m_WorldBounds[(int)type].valid();
}

const alm::aabox3f& alm::gfx::SceneGraphNode::GetWorldBounds(SceneContentType type) const
{ 
	assert(HasBoundsCategory(type));
	return m_WorldBounds[(int)type]; 
}

bool alm::gfx::SceneGraphNode::Test(SceneContentType boundsType, std::span<const plane3f> planes) const
{
	assert(HasBoundsCategory(boundsType));
	assert(m_WorldBounds[(int)boundsType].valid());

	for (const auto& plane : planes)
	{
		if (!m_WorldBounds[(int)boundsType].test(plane))
			return false;
	}
	return true;
}

void alm::gfx::SceneGraphNode::PropagateDirtyFlags(DirtyFlags flags)
{
    for (auto walker = SceneGraph::Walker(this); walker; walker.Up())
    {
        walker->m_DirtyFlags |= flags;
    }
}