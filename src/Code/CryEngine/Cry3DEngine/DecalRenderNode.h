// Copyright 2005-2021 Crytek GmbH / Crytek Group. All rights reserved.

#pragma once

#include "DecalManager.h"

class CDecalRenderNode final : public IDecalRenderNode, public Cry3DEngineBase
{
public:
	// IDecalRenderNode
	virtual void                    SetDecalProperties(const SDecalProperties& properties) override;
	virtual const SDecalProperties* GetDecalProperties() const override;
	virtual const Matrix34&         GetMatrix() const override { return m_Matrix; }
	virtual void                    CleanUpOldDecals() override;
	virtual void                    SetMeldProperties(const SDecalMeldProperties* pProperties) override;
	// ~IDecalRenderNode

	// IRenderNode
	virtual IRenderNode*     Clone() const override;
	virtual void             SetMatrix(const Matrix34& mat) override;

	virtual EERType          GetRenderNodeType() const override { return eERType_Decal; }
	virtual const char*      GetEntityClassName() const override;
	virtual const char*      GetName() const override;
	virtual Vec3             GetPos(bool bWorldOnly = true) const override;
	virtual void             Render(const SRendParams& rParam, const SRenderingPassInfo& passInfo) override;
	virtual IPhysicalEntity* GetPhysics() const override;
	virtual void             SetPhysics(IPhysicalEntity*) override;
	virtual void             SetMaterial(IMaterial* pMat) override;
	virtual IMaterial*       GetMaterial(Vec3* pHitPos = 0) const override;
	virtual IMaterial*       GetMaterialOverride() const override { return m_pMaterial; }
	virtual float            GetMaxViewDist() const override;
	virtual void             Precache() override;
	virtual void             GetMemoryUsage(ICrySizer* pSizer) const override;

	virtual const AABB       GetBBox() const override { return m_WSBBox; }
	virtual void             SetBBox(const AABB& WSBBox) override { m_WSBBox = WSBBox; }
	virtual void             FillBBox(AABB& aabb) const override { aabb = GetBBox(); }
	virtual void             OffsetPosition(const Vec3& delta) override;

	virtual uint8            GetSortPriority() const override { return m_decalProperties.m_sortPrio; }

	virtual void             SetLayerId(uint16 nLayerId) override { m_nLayerId = nLayerId; Get3DEngine()->C3DEngine::UpdateObjectsLayerAABB(this); }
	virtual uint16           GetLayerId() const override { return m_nLayerId; }

	// Implementation not currently needed, but required due to assertion in IRenderNode::SetOwnerEntity default implementation
	virtual void SetOwnerEntity(IEntity* pEntity) override {}
	// ~IRenderNode

	static void              ResetDecalUpdatesCounter()  { CDecalRenderNode::m_nFillBigDecalIndicesCounter = 0; }

	// SetMatrix only supports changing position, this will do the full transform
	void SetMatrixFull(const Matrix34& mat);

	// Called when a mesh render node was added, moved or removed: meld decals touching it have to copy the geometry again
	static void OnMeldGeometryChanged(const IRenderNode* pNode, const AABB& nodeBBox);
public:
	CDecalRenderNode();
	void RequestUpdate() { m_updateRequested = true; DeleteDecals(); }
	void DeleteDecals();

private:
	~CDecalRenderNode();
	void CreateDecals();
	void ProcessUpdateRequest();
	void UpdateAABBFromRenderMeshes();
	bool CheckForceDeferred();

	void CreatePlanarDecal();
	void CreateDecalOnStaticObjects();
	void CreateDecalOnTerrain();

	// Meld decal: an overlay made of the triangles of the models inside the box, one mesh per model and material
	struct SMeldLayer
	{
		_smart_ptr<IMaterial>   pMaterial;   // variant of the model's material which can be drawn as an overlay blended by vertex alpha
		_smart_ptr<IRenderMesh> pRenderMesh;
		int                     sortOffset;  // copies of the same model share one, models are drawn in their order
	};

	void       SetMeldEnabled(bool bEnable);
	void       BuildMeldLayers();
	void       FreeMeldLayers();
	AABB       GetMeldBBox() const;
	void       UpdateMeldMaterials();
	IMaterial* GetMeldLayerMaterial(IMaterial* pSourceMaterial);
	void       RenderMeld(const SRendParams& rParam, const SRenderingPassInfo& passInfo);

private:
	Vec3                  m_pos;
	AABB                  m_localBounds;
	_smart_ptr<IMaterial> m_pOverrideMaterial;
	_smart_ptr<IMaterial> m_pMaterial;
	bool                  m_updateRequested;
	SDecalProperties      m_decalProperties;
	std::vector<CDecal*>  m_decals;
	AABB                  m_WSBBox;
	Matrix34              m_Matrix;
	uint32                m_nLastRenderedFrameId;
	uint16                m_nLayerId;
	IPhysicalEntity*      m_physEnt;
	bool                  m_meld;
	SDecalMeldProperties  m_meldProperties;
	std::vector<SMeldLayer> m_meldLayers;
	std::vector<std::pair<_smart_ptr<IMaterial>, _smart_ptr<IMaterial>>> m_meldMaterialCache; // source material -> overlay variant
	std::vector<const IRenderNode*> m_meldSourceNodes; // nodes the geometry was copied from, only compared, never dereferenced
	Vec3                  m_meldOrigin;
	bool                  m_meldDirty;
	bool                  m_meldIncomplete;   // a model had no mesh yet (streaming), the build is repeated later
	uint32                m_meldRetryFrameId;

public:
	static int m_nFillBigDecalIndicesCounter;
};
