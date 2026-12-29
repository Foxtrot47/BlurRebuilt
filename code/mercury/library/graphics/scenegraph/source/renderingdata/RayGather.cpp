#include "stdafx.h"

// [Blur2PC][Vulkan] See RayGather.h.
#include "SceneGraph/RenderingData/RayGather.h"
#include "SceneGraph/RenderingData/StaticRenderListNode.h"
#include "SceneGraph/RenderingData/ModelInstanceNode.h"
#include "SceneGraph/RenderingData/ModelInstanceCullNode.h"
#include "SceneGraph/SceneGraphImpl.h"
#include "SceneGraph/View.h"
#include "SceneGraph/Visitor.h"

#include "RenderingData/RenderingData.h"

#include <display/device/RayScene.h>
#define FX_ALLOW_INCLUDE	// the name of an effect
#include <fx/fx.h>
#include <fx/Effect.h>

#include <cfloat>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <shlwapi.h>

namespace SceneGraph
{

namespace
{

typedef RenderingData::Target::RenderListNode	T_Node;
typedef RenderingData::RenderListNode::Primitive	T_Primitive;

// Where a primitive's g_mWorld comes from. The last material set before the draw decides.
struct S_World
{
	// Fixed: known now, identity if nothing sets it. The others are in the model instance's material list:
	// a matrix by itself, or one of the parameters of a material.
	enum E_Kind { None, Fixed, Matrix, Material };
	E_Kind	kind;
	float	transform[3][4];
	S32		index;
};

// Pieces that always move and show together: one mesh of the ray scene.
struct S_Part
{
	UINT	mesh;
	S_World	world;
	S32		element;	// of a model
	U32		views;		// view types that draw it
	bool	ranged;		// shown only within a range of distances from the camera, measured to its bounds
	RenderingData::Bounds	bounds;
};

struct S_NodeParts
{
	U64					signature;	// of the buffers it was built from
	std::vector<S_Part>	parts;
	bool				seen;
};

// Engine matrices are for row vectors: 16 floats hold rows, 12 hold the first three columns.
void ReadTransform(const F32* m, const S32 count, float (&transform)[3][4])
{
	for (int r = 0; r < 3; ++r)
		for (int c = 0; c < 4; ++c)
			transform[r][c] = count == 12 ? m[r * 4 + c] : m[c * 4 + r];
}

// Follows a material as RenderingData::Target::Context::SetMaterial does.
void FindWorld(const T_Node& node, const RenderingData::MaterialIndex material, S_World& world)
{
	const RenderingData::MaterialListData& data = node.GetConstantMaterialListData();
	if (material.listIndex == 1 && material.index >= 0)
	{
		world.kind = S_World::Material;
		world.index = material.index;
		return;
	}
	if (material.listIndex != 0 || material.index < 0 || material.index >= data.GetNumMaterials())
		return;
	const RenderingData::Material& values = data.GetMaterial(material.index);
	const RenderingData::MaterialType& type = node.GetConstantMaterialTypes().GetMaterialType(values.GetTypeIndex());
	for (S32 e = 0; e < type.GetNumElements(); ++e)
	{
		const RenderingData::MaterialElement& element = type.GetElement(e);
		if (element.type == RenderingData::MATERIAL_ELEMENT_TYPE_MATERIAL_INDEX)
		{
			for (S32 i = 0; i < element.count; ++i)
				FindWorld(node, values.GetData<RenderingData::MaterialIndex>(type.GetOffset(e, i)), world);
		}
		else if (element.name == "g_mWorld")
		{
			if (element.type == RenderingData::MATERIAL_ELEMENT_TYPE_F32)
			{
				world.kind = S_World::Fixed;
				ReadTransform((const F32*)values.GetData(type.GetOffset(e, 0)), element.count, world.transform);
			}
			else if (element.type == RenderingData::MATERIAL_ELEMENT_TYPE_DATA_INDEX)
			{
				const RenderingData::MaterialIndex source = values.GetData<RenderingData::MaterialIndex>(type.GetOffset(e, 0));
				if (source.listIndex == 0)
				{
					const RenderingData::Material& matrix = data.GetMaterial(source.index);
					world.kind = S_World::Fixed;
					ReadTransform((const F32*)matrix.GetData(), matrix.GetDataSize() / sizeof(F32), world.transform);
				}
				else
				{
					world.kind = S_World::Matrix;
					world.index = source.index;
				}
			}
		}
	}
}

template<class Streams>
void FindWorldOfStreams(const T_Node& node, const Streams& streams, S_World& world)
{
	for (S32 i = 0; i < streams.Size(); ++i)
		if (streams[i].streamIndex != -1)
			FindWorld(node, streams[i].material, world);
}

bool FindPiece(const T_Node& node, const T_Primitive& primitive, const bool opaque, Display::S_RayPiece& piece)
{
	const Display2::C_IndexBuffer* indices = node.GetIndexBuffer(primitive.indexBufferIndex);
	if (!indices || !indices->m_pd3dIndexBuffer || !primitive.lods.Size() || !primitive.lods[0].nVertices)
		return false;
	if (primitive.primitiveType != Display::E_PrimitiveType_TriangleList && primitive.primitiveType != Display::E_PrimitiveType_TriangleStrip)
		return false;

	// Skinned pieces hold the bind pose; the effect build names them (shaders.jam, ExpandWithSkinning).
	const FX::Effect* effect = node.GetEffect(primitive.effect);
	if (!effect || StrStrIA(effect->Name.Chars(), "_skin"))
		return false;

	const Display2::C_VertexDeclaration* declaration = node.GetVertexDeclaration(primitive.vertexDeclaration);
	const Display2::C_VertexElement* position = NULL;
	for (S32 i = 0; declaration && i < declaration->GetElementCount(); ++i)
	{
		const Display2::C_VertexElement& element = declaration->m_Elements[i];
		if (element.GetUsage() == Display2::E_VertexElementUsage_Position && element.GetUsageIndex() == 0)
			position = &element;
	}
	if (!position)
		return false;

	switch (position->GetType())
	{
	case Display2::E_VertexElementType_F32_3:	piece.format = DXGI_FORMAT_R32G32B32_FLOAT;		break;
	case Display2::E_VertexElementType_F16_4:	piece.format = DXGI_FORMAT_R16G16B16A16_FLOAT;	break;
	default:	return false;	// four floats are a sprite's centre; the vertex shader turns it to the camera
	}

	for (S32 i = 0; i < primitive.primitiveStreams.Size(); ++i)
	{
		const RenderingData::RenderListNode::PrimitiveStream& stream = primitive.primitiveStreams[i];
		if (stream.streamIndex != position->GetStream())
			continue;
		const RenderingData::Target::VertexBufferData& vertices = node.GetVertexBuffers(stream.vertexBuffer);
		if (!vertices.pBuffer || !vertices.pBuffer->m_pd3dVertexBuffer)
			return false;
		piece.vertices = vertices.pBuffer->m_pd3dVertexBuffer;
		piece.vertexOffset = stream.vertexOffset + position->GetOffset();
		piece.stride = vertices.vertexSize;
		piece.vertexCount = primitive.lods[0].minIndex + primitive.lods[0].nVertices;
		piece.indices = indices->m_pd3dIndexBuffer;
		piece.firstIndex = primitive.lods[0].offset;
		piece.indexCount = primitive.lods[0].nIndices;
		piece.wide = indices->GetFormat() == Display2::E_IndexFormat_32;
		piece.strip = primitive.primitiveType == Display::E_PrimitiveType_TriangleStrip;
		piece.opaque = opaque;
		return true;
	}
	return false;
}

U64 Signature(const T_Node& node)
{
	U64 hash = 14695981039346656037ull;
	const auto add = [&](const void* buffer) { hash = (hash ^ (U64)(size_t)buffer) * 1099511628211ull; };
	for (S32 i = 0; i < node.GetNumVertexBuffers(); ++i)
	{
		const Display2::C_VertexBuffer* buffer = node.GetVertexBuffers(i).pBuffer;
		add(buffer ? buffer->m_pd3dVertexBuffer : NULL);
	}
	for (S32 i = 0; i < node.GetNumIndexBuffers(); ++i)
	{
		const Display2::C_IndexBuffer* buffer = node.GetIndexBuffer(i);
		add(buffer ? buffer->m_pd3dIndexBuffer : NULL);
	}
	return hash;
}

// Parts are grouped by everything that decides where and whether they show.
struct S_PartKey
{
	S32		kind, index, element;
	U32		views;
	S32		single;	// tells apart the pieces of a level that have a range each
	float	distanceMin, distanceMax;
	float	transform[3][4];
	bool operator<(const S_PartKey& other) const { return memcmp(this, &other, sizeof(*this)) < 0; }
};

class C_RayGatherer : public I_Visitor
{
public:
	void Update(const C_SceneGraph& sceneGraph, const C_View& view)
	{
		m_pScene = Display::RayScene();
		m_ViewTypeFlag = view.GetTypeFlag();
		Maths::Store(view.GetViewData().viewSettings3D.GetCameraPosition(), &m_Eye);
		m_InstanceScale = view.GetViewData().instanceDrawDistanceScale;
		m_ModelScale = view.GetViewData().modelInstanceDrawDistanceScale;
		m_Placements.clear();
		m_Models.clear();
		for (auto& item : m_Nodes)
			item.second.seen = false;
		sceneGraph.Accept(*this);
		// Nodes come and go with the level and its streaming; models that are only hidden return,
		// and the ray scene drops their meshes itself once the game frees the buffers.
		for (auto item = m_Nodes.begin(); item != m_Nodes.end();)
		{
			if (!item->second.seen && !Alive(item->second))
				item = m_Nodes.erase(item);
			else
				++item;
		}
		m_pScene->Update(m_Placements.data(), (UINT)m_Placements.size());
	}

	virtual void Visit(const I_GatherNode& node) {}
	virtual void Visit(const C_LevelInstance& node) {}
	virtual void Visit(const C_CachedStaticScene& node) {}
	virtual void Visit(const C_CachedRenderListNode& node) {}
	virtual void Visit(const C_ModelInstanceFlatList& node) {}
	virtual void Visit(const C_LightManager& node) {}
	virtual void Visit(const C_SceneGraph& sceneGraph) {}

	virtual void Visit(const C_StaticRenderListNode& node)
	{
		if (!node.GetRenderListNode())
			return;
		for (const S_Part& part : Parts(*node.GetRenderListNode(), false).parts)
		{
			// matrices animated by the level: not handled yet
			if (!Shown(part.views) || part.world.kind >= S_World::Matrix)
				continue;
			if (part.ranged)
			{
				float nearest = 0.f, farthest = 0.f;
				for (int i = 0; i < 3; ++i)
				{
					const float below = (&part.bounds.aabbMin.x)[i] - (&m_Eye.x)[i], above = (&m_Eye.x)[i] - (&part.bounds.aabbMax.x)[i];
					const float outside = Maths::Max(0.f, Maths::Max(below, above)), across = Maths::Max(fabsf(below), fabsf(above));
					nearest += outside * outside;
					farthest += across * across;
				}
				if (!InRange(part, sqrtf(nearest), sqrtf(farthest), m_InstanceScale))
					continue;
			}
			Place(part, part.world.transform);
		}
	}

	virtual void Visit(const C_ModelInstance& model)
	{
		// a portal list holds a model once for every room it touches
		if (!model.GetRenderListNode() || !Shown(model.GetVisibilityFlags()) || !m_Models.insert(&model).second)
			return;
		const RenderingData::MaterialListData* data = model.GetMaterialListData();
		const I_ModelInstanceCullNode* cull = model.GetCullNode();
		float distance = 0.f, radius = 0.f;
		if (cull)
		{
			const MathsStorage::Float4& centre = (const MathsStorage::Float4&)cull->centre;
			const float x = centre.x - m_Eye.x, y = centre.y - m_Eye.y, z = centre.z - m_Eye.z;
			distance = sqrtf(x * x + y * y + z * z);
			radius = cull->GetRadius();
		}
		for (const S_Part& part : Parts(*model.GetRenderListNode(), true).parts)
		{
			if (!Shown(part.views) || !model.GetElementVisibility(part.element) ||
				(part.ranged && !InRange(part, distance - radius, distance + radius, m_ModelScale)))
				continue;
			float transform[3][4];
			if (part.world.kind == S_World::Matrix)
			{
				if (part.world.index >= data->GetNumMaterials())
					continue;
				const RenderingData::Material& matrix = data->GetMaterial(part.world.index);
				ReadTransform((const F32*)matrix.GetData(), matrix.GetDataSize() / sizeof(F32), transform);
				Place(part, transform);
			}
			else if (part.world.kind == S_World::Fixed)
				Place(part, part.world.transform);
			else if ((part.world.kind == S_World::Material && FindModelWorld(model, part.world.index, transform)) ||
				FindModelWorld(model, model.GetMaterialIndex().index, transform))	// the whole model's: C_Context::BindModelInstance
				Place(part, transform);
		}
	}

private:
	static bool FindModelWorld(const C_ModelInstance& model, const S32 index, float (&transform)[3][4])
	{
		const RenderingData::MaterialListData* data = model.GetMaterialListData();
		if (!model.GetMaterialListTypes() || index < 0 || index >= data->GetNumMaterials())
			return false;
		const RenderingData::Material& values = data->GetMaterial(index);
		const RenderingData::MaterialType& type = model.GetMaterialListTypes()->GetMaterialType(values.GetTypeIndex());
		for (S32 e = 0; e < type.GetNumElements(); ++e)
		{
			if (type.GetElement(e).name == "g_mWorld" && type.GetElement(e).type == RenderingData::MATERIAL_ELEMENT_TYPE_F32)
			{
				ReadTransform((const F32*)values.GetData(type.GetOffset(e, 0)), type.GetElement(e).count, transform);
				return true;
			}
		}
		return false;
	}

	bool Shown(const U32 views) const { return (m_ViewTypeFlag & views) == m_ViewTypeFlag; }

	static bool InRange(const S_Part& part, const float nearest, const float farthest, const float scale)
	{
		return farthest > part.bounds.distanceMin * scale && nearest < part.bounds.distanceMax * scale;
	}

	bool Alive(const S_NodeParts& node) const
	{
		for (const S_Part& part : node.parts)
			if (!m_pScene->Contains(part.mesh))
				return false;
		return !node.parts.empty();
	}

	void Place(const S_Part& part, const float (&transform)[3][4])
	{
		Display::S_RayPlacement placement;
		placement.mesh = part.mesh;
		memcpy(placement.transform, transform, sizeof(placement.transform));
		placement.id = part.mesh;
		m_Placements.push_back(placement);
	}

	const S_NodeParts& Parts(const T_Node& node, const bool model)
	{
		const U64 signature = Signature(node);
		S_NodeParts& cached = m_Nodes[&node];
		cached.seen = true;
		if (cached.signature == signature && (cached.parts.empty() || Alive(cached)))
			return cached;
		for (const S_Part& part : cached.parts)
			m_pScene->RemoveMesh(part.mesh);
		cached.parts.clear();
		cached.signature = signature;
		Build(node, model, cached);
		return cached;
	}

	static S_PartKey Key(const S_World& world, const U32 flags, const RenderingData::Bounds& bounds, const S32 single)
	{
		S_PartKey key;
		memset(&key, 0, sizeof(key));
		key.kind = world.kind;
		key.index = world.kind >= S_World::Matrix ? world.index : 0;
		key.element = flags & 0xffff;
		key.views = ~(flags >> 16);
		key.distanceMin = bounds.distanceMin;
		key.distanceMax = bounds.distanceMax;
		key.single = Ranged(bounds) ? single : -1;
		if (world.kind < S_World::Matrix)
			memcpy(key.transform, world.transform, sizeof(key.transform));
		return key;
	}
	static bool Ranged(const RenderingData::Bounds& bounds) { return bounds.distanceMin > 0.f || bounds.distanceMax < FLT_MAX / 8.f; }	// the exporter's "no limit" is a quarter of FLT_MAX
	static S_World Identity()
	{
		S_World world;
		memset(&world, 0, sizeof(world));
		world.transform[0][0] = world.transform[1][1] = world.transform[2][2] = 1.f;
		return world;
	}
	static void AddPart(S_NodeParts& parts, const S_PartKey& key, const UINT mesh, const RenderingData::Bounds& bounds)
	{
		S_Part part;
		part.mesh = mesh;
		part.world.kind = (S_World::E_Kind)key.kind;
		part.world.index = key.index;
		memcpy(part.world.transform, key.transform, sizeof(key.transform));
		part.element = key.element;
		part.views = key.views;
		part.bounds = bounds;
		part.ranged = Ranged(bounds);
		if (mesh)
			parts.parts.push_back(part);
	}

	void Build(const T_Node& node, const bool model, S_NodeParts& parts)
	{
		const RenderingData::RenderPass passes[] = { RenderingData::RENDER_PASS_OPAQUE, RenderingData::RENDER_PASS_ALPHA_TEST };
		typedef std::vector<std::pair<S32, bool> > T_Bases;	// base primitives placed together, and whether opaque
		struct S_Group { std::vector<Display::S_RayPiece> pieces; T_Bases bases; RenderingData::Bounds bounds; bool any = false;
			void Add(const RenderingData::Bounds& more) { if (any) bounds.SetUnion(more); else bounds = more; any = true; } };
		std::map<S_PartKey, S_Group> primitives, instances;
		for (S32 p = 0; p < 2; ++p)
		{
			if (passes[p] >= node.GetRenderPassInfoSize())
				continue;
			const RenderingData::RenderListNode::RenderPassInfo& pass = node.GetRenderPassInfo(passes[p]);
			for (S32 i = pass.primitiveOffset; i < pass.primitiveOffset + pass.nPrimitives; ++i)
			{
				const T_Primitive& primitive = node.GetPrimitive(i);
				Display::S_RayPiece piece;
				if (!FindPiece(node, primitive, p == 0, piece))
					continue;
				S_World world = Identity();
				FindWorld(node, primitive.instanceMaterial, world);
				FindWorld(node, primitive.baseMaterial, world);
				FindWorldOfStreams(node, primitive.primitiveStreams, world);
				S_Group& group = primitives[Key(world, primitive.flags, node.GetPrimitiveBounds(i), model ? -1 : i)];
				group.pieces.push_back(piece);
				group.Add(node.GetPrimitiveBounds(i));
			}
			for (S32 i = pass.instanceOffset; i < pass.instanceOffset + pass.nInstances; ++i)
			{
				const RenderingData::RenderListNode::Instance& instance = node.GetInstance(i);
				const T_Primitive& primitive = node.GetBasePrimitive(instance.primitiveIndex);
				S_World world = Identity();
				FindWorld(node, instance.material, world);
				FindWorldOfStreams(node, instance.primitiveStreams, world);
				FindWorld(node, primitive.baseMaterial, world);
				FindWorldOfStreams(node, primitive.primitiveStreams, world);
				S_Group& group = instances[Key(world, instance.flags, node.GetInstanceBounds(i), -1)];
				group.bases.push_back(std::make_pair(instance.primitiveIndex, p == 0));
				group.Add(node.GetInstanceBounds(i));
			}
		}
		for (const auto& item : primitives)
			AddPart(parts, item.first, m_pScene->AddMesh(item.second.pieces.data(), (UINT)item.second.pieces.size()), item.second.bounds);

		// the same base primitives placed elsewhere share a mesh
		std::map<T_Bases, UINT> shared;
		for (const auto& item : instances)
		{
			auto found = shared.find(item.second.bases);
			if (found == shared.end())
			{
				std::vector<Display::S_RayPiece> pieces;
				for (const auto& base : item.second.bases)
				{
					Display::S_RayPiece piece;
					if (FindPiece(node, node.GetBasePrimitive(base.first), base.second, piece))
						pieces.push_back(piece);
				}
				found = shared.insert(std::make_pair(item.second.bases, pieces.empty() ? 0 : m_pScene->AddMesh(pieces.data(), (UINT)pieces.size()))).first;
			}
			AddPart(parts, item.first, found->second, item.second.bounds);
		}
	}

	Display::I_RayScene*							m_pScene;
	U32												m_ViewTypeFlag;
	MathsStorage::Float3							m_Eye;
	float											m_InstanceScale, m_ModelScale;
	std::unordered_map<const T_Node*, S_NodeParts>	m_Nodes;
	std::vector<Display::S_RayPlacement>			m_Placements;
	std::unordered_set<const C_ModelInstance*>		m_Models;
};

} // namespace

void UpdateRayScene(const C_SceneGraph& sceneGraph, const C_View& view)
{
	static C_RayGatherer gatherer;
	if (Display::RayScene() && Display::RayScene()->Viewing())	// nothing else traces rays yet
		gatherer.Update(sceneGraph, view);
}

} // namespace SceneGraph
