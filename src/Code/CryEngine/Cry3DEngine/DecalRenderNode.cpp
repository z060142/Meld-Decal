// Copyright 2005-2021 Crytek GmbH / Crytek Group. All rights reserved.

#include "StdAfx.h"
#include "DecalRenderNode.h"
#include "VisAreas.h"
#include "ObjMan.h"
#include "MatMan.h"
#include "terrain.h"

int CDecalRenderNode::m_nFillBigDecalIndicesCounter = 0;

CDecalRenderNode::CDecalRenderNode()
	: m_pos(0, 0, 0)
	, m_localBounds(Vec3(-1, -1, -1), Vec3(1, 1, 1))
	, m_pOverrideMaterial(NULL)
	, m_pMaterial(NULL)
	, m_updateRequested(false)
	, m_decalProperties()
	, m_decals()
	, m_nLastRenderedFrameId(0)
	, m_nLayerId(0)
	, m_physEnt(0)
	, m_meld(false)
	, m_meldOrigin(ZERO)
	, m_meldDirty(false)
	, m_meldIncomplete(false)
	, m_meldRetryFrameId(0)
{
	GetInstCount(GetRenderNodeType())++;

	m_Matrix.SetIdentity();
}

CDecalRenderNode::~CDecalRenderNode()
{
	GetInstCount(GetRenderNodeType())--;

	SetMeldEnabled(false);
	DeleteDecals();
	Get3DEngine()->FreeRenderNodeState(this);
	if (m_physEnt)
		gEnv->pPhysicalWorld->DestroyPhysicalEntity(m_physEnt);
}

const SDecalProperties* CDecalRenderNode::GetDecalProperties() const
{
	return &m_decalProperties;
}

void CDecalRenderNode::SetMeldProperties(const SDecalMeldProperties* pProperties)
{
	if (pProperties)
	{
		const bool bMaterialParams = pProperties->m_diffuse != m_meldProperties.m_diffuse || pProperties->m_normal != m_meldProperties.m_normal ||
		                             pProperties->m_specular != m_meldProperties.m_specular || pProperties->m_range != m_meldProperties.m_range;

		m_meldProperties = *pProperties;

		if (bMaterialParams)
			UpdateMeldMaterials();
	}

	SetMeldEnabled(pProperties != nullptr);
	m_meldDirty = m_meld;
}

void CDecalRenderNode::DeleteDecals()
{
	for (size_t i(0); i < m_decals.size(); ++i)
		delete m_decals[i];

	m_decals.resize(0);
}

void CDecalRenderNode::CreatePlanarDecal()
{
	CryEngineDecalInfo decalInfo;

	// necessary params
	decalInfo.vPos = m_decalProperties.m_pos;
	decalInfo.vNormal = m_decalProperties.m_normal;
	decalInfo.fSize = m_decalProperties.m_radius;
	decalInfo.pExplicitRightUpFront = &m_decalProperties.m_explicitRightUpFront;
	cry_strcpy(decalInfo.szMaterialName, m_pMaterial->GetName());
	decalInfo.sortPrio = m_decalProperties.m_sortPrio;

	// default for all other
	decalInfo.pIStatObj = NULL;
	decalInfo.ownerInfo.pRenderNode = NULL;
	decalInfo.fLifeTime = 1.0f; // default life time for rendering, decal won't grow older as we don't update it
	decalInfo.vHitDirection = Vec3(0, 0, 0);
	decalInfo.fGrowTime = 0;
	decalInfo.preventDecalOnGround = true;
	decalInfo.fAngle = 0;

	CDecal* pDecal(new CDecal);
	if (m_p3DEngine->CreateDecalInstance(decalInfo, pDecal))
		m_decals.push_back(pDecal);
	else
		delete pDecal;
}

void CDecalRenderNode::CreateDecalOnStaticObjects()
{
	CTerrain* pTerrain(GetTerrain());
	CVisAreaManager* pVisAreaManager(GetVisAreaManager());
	PodArray<SRNInfo> decalReceivers;

	if (GetEntityVisArea())
	{
		if (pTerrain)
			pTerrain->GetObjectsAround(m_decalProperties.m_pos, m_decalProperties.m_radius, &decalReceivers, true, false);
		else if (pVisAreaManager)
			pVisAreaManager->GetObjectsAround(m_decalProperties.m_pos, m_decalProperties.m_radius, &decalReceivers, true);
	}

	// delete vegetations
	for (int nRecId(0); nRecId < decalReceivers.Count(); ++nRecId)
	{
		EERType eType = decalReceivers[nRecId].pNode->GetRenderNodeType();
		if (eType != eERType_Brush && eType != eERType_MovableBrush)
		{
			decalReceivers.DeleteFastUnsorted(nRecId);
			nRecId--;
		}
	}

	for (int nRecId(0); nRecId < decalReceivers.Count(); ++nRecId)
	{
		CryEngineDecalInfo decalInfo;

		// necessary params
		decalInfo.vPos = m_decalProperties.m_pos;
		decalInfo.vNormal = m_decalProperties.m_normal;
		decalInfo.vHitDirection = -m_decalProperties.m_normal;
		decalInfo.fSize = m_decalProperties.m_radius;
		decalInfo.pExplicitRightUpFront = &m_decalProperties.m_explicitRightUpFront;
		cry_strcpy(decalInfo.szMaterialName, m_pMaterial->GetName());
		decalInfo.sortPrio = m_decalProperties.m_sortPrio;

		if (GetCVars()->e_DecalsMerge)
			decalInfo.ownerInfo.pDecalReceivers = &decalReceivers;
		else
			decalInfo.ownerInfo.pRenderNode = decalReceivers[nRecId].pNode;

		decalInfo.ownerInfo.nRenderNodeSlotId = 0;
		decalInfo.ownerInfo.nRenderNodeSlotSubObjectId = -1;

		// default for all other
		decalInfo.pIStatObj = NULL;
		decalInfo.fLifeTime = 1.0f; // default life time for rendering, decal won't grow older as we don't update it
		decalInfo.fGrowTime = 0;
		decalInfo.preventDecalOnGround = false;
		decalInfo.fAngle = 0;

		IStatObj* pMainStatObj = decalInfo.ownerInfo.pRenderNode->GetEntityStatObj();
		if (!pMainStatObj)
			continue;

		// in case of multi-sub-objects, spawn decal on each visible sub-object
		int nSubObjCount = pMainStatObj->GetSubObjectCount();
		if (!GetCVars()->e_DecalsMerge && nSubObjCount)
		{
			for (int nSubObjId = 0; nSubObjId < nSubObjCount; nSubObjId++)
			{
				CStatObj::SSubObject* const __restrict pSubObj = (CStatObj::SSubObject*)pMainStatObj->GetSubObject(nSubObjId);
				if (CStatObj* const __restrict pSubStatObj = (CStatObj*)pSubObj->pStatObj)
					if (pSubObj->nType == STATIC_SUB_OBJECT_MESH && !pSubObj->bHidden && !(pSubStatObj->m_nFlags & STATIC_OBJECT_HIDDEN))
					{
						CDecal* pDecal(new CDecal);
						decalInfo.ownerInfo.nRenderNodeSlotSubObjectId = nSubObjId;

						if (m_p3DEngine->CreateDecalInstance(decalInfo, pDecal))
						{
							m_decals.push_back(pDecal);
							assert(!GetCVars()->e_DecalsMerge || pDecal->m_eDecalType == eDecalType_WS_Merged);
						}
						else
						{
							delete pDecal;
						}
					}
			}
		}
		else
		{
			CDecal* pDecal(new CDecal);
			if (m_p3DEngine->CreateDecalInstance(decalInfo, pDecal))
			{
				m_decals.push_back(pDecal);
				assert(!GetCVars()->e_DecalsMerge || pDecal->m_eDecalType == eDecalType_WS_Merged);
			}
			else
			{
				delete pDecal;
			}
		}

		if (GetCVars()->e_DecalsMerge)
			break;
	}
}

void CDecalRenderNode::CreateDecalOnTerrain()
{
	float terrainHeight(GetTerrain()->GetZApr(m_decalProperties.m_pos.x, m_decalProperties.m_pos.y));
	float terrainDelta(m_decalProperties.m_pos.z - terrainHeight);
	if (terrainDelta < m_decalProperties.m_radius && terrainDelta > -0.5f)
	{
		CryEngineDecalInfo decalInfo;

		// necessary params
		decalInfo.vPos = Vec3(m_decalProperties.m_pos.x, m_decalProperties.m_pos.y, terrainHeight);
		decalInfo.vNormal = Vec3(0, 0, 1);
		decalInfo.vHitDirection = Vec3(0, 0, -1);
		decalInfo.fSize = m_decalProperties.m_radius;// - terrainDelta;
		decalInfo.pExplicitRightUpFront = &m_decalProperties.m_explicitRightUpFront;
		cry_strcpy(decalInfo.szMaterialName, m_pMaterial->GetName());
		decalInfo.sortPrio = m_decalProperties.m_sortPrio;

		// default for all other
		decalInfo.pIStatObj = NULL;
		decalInfo.ownerInfo.pRenderNode = 0;
		decalInfo.fLifeTime = 1.0f; // default life time for rendering, decal won't grow older as we don't update it
		decalInfo.fGrowTime = 0;
		decalInfo.preventDecalOnGround = false;
		decalInfo.fAngle = 0;

		CDecal* pDecal(new CDecal);
		if (m_p3DEngine->CreateDecalInstance(decalInfo, pDecal))
			m_decals.push_back(pDecal);
		else
			delete pDecal;
	}
}

void CDecalRenderNode::CreateDecals()
{
	DeleteDecals();

	if (m_decalProperties.m_deferred)
		return;

	IMaterial* pMaterial(GetMaterial());

	assert(0 != pMaterial && "CDecalRenderNode::CreateDecals() -- Invalid Material!");
	if (!pMaterial)
		return;

	switch (m_decalProperties.m_projectionType)
	{
	case SDecalProperties::ePlanar:
		{
			CreatePlanarDecal();
			break;
		}
	case SDecalProperties::eProjectOnStaticObjects:
		{
			CreateDecalOnStaticObjects();
			break;
		}
	case SDecalProperties::eProjectOnTerrain:
		{
			CreateDecalOnTerrain();
			break;
		}
	case SDecalProperties::eProjectOnTerrainAndStaticObjects:
		{
			CreateDecalOnStaticObjects();
			CreateDecalOnTerrain();
			break;
		}
	default:
		{
			assert(!"CDecalRenderNode::CreateDecals() : Unsupported decal projection type!");
			break;
		}
	}
}

void CDecalRenderNode::ProcessUpdateRequest()
{
	if (!m_updateRequested || m_nFillBigDecalIndicesCounter >= GetCVars()->e_DecalsMaxUpdatesPerFrame)
		return;

	CreateDecals();
	m_updateRequested = false;
}

void CDecalRenderNode::UpdateAABBFromRenderMeshes()
{
	if (m_decalProperties.m_projectionType == SDecalProperties::eProjectOnStaticObjects ||
	    m_decalProperties.m_projectionType == SDecalProperties::eProjectOnTerrain ||
	    m_decalProperties.m_projectionType == SDecalProperties::eProjectOnTerrainAndStaticObjects)
	{
		AABB WSBBox;
		WSBBox.Reset();
		for (size_t i(0); i < m_decals.size(); ++i)
		{
			CDecal* pDecal(m_decals[i]);
			if (pDecal && pDecal->m_pRenderMesh && pDecal->m_eDecalType != eDecalType_OS_OwnersVerticesUsed)
			{
				AABB aabb;
				pDecal->m_pRenderMesh->GetBBox(aabb.min, aabb.max);
				if (pDecal->m_eDecalType == eDecalType_WS_Merged || pDecal->m_eDecalType == eDecalType_WS_OnTheGround)
				{
					aabb.min += pDecal->m_vPos;
					aabb.max += pDecal->m_vPos;
				}
				WSBBox.Add(aabb);
			}
		}

		if (!WSBBox.IsReset())
			m_WSBBox = WSBBox;
	}
}

//special check for def decals forcing
bool CDecalRenderNode::CheckForceDeferred()
{
	if (m_pMaterial != NULL)
	{
		SShaderItem& sItem = m_pMaterial->GetShaderItem(0);
		if (sItem.m_pShaderResources != NULL)
		{
			float fCosA = m_decalProperties.m_normal.GetNormalized().Dot(Vec3(0, 0, 1));
			if (fCosA > 0.5f)
				return false;

			if (SEfResTexture* pEnvRes0 = sItem.m_pShaderResources->GetTexture(EFTT_ENV))
			{
				if (pEnvRes0->m_Sampler.m_pITex == NULL)
				{
					m_decalProperties.m_projectionType = SDecalProperties::ePlanar;
					m_decalProperties.m_deferred = true;
					return true;
				}
			}
			else
			{
				m_decalProperties.m_projectionType = SDecalProperties::ePlanar;
				m_decalProperties.m_deferred = true;
				return true;
			}
		}
	}
	return false;
}

void CDecalRenderNode::SetDecalProperties(const SDecalProperties& properties)
{
	// update bounds
	m_localBounds = AABB(-properties.m_radius * Vec3(1, 1, 1), properties.m_radius * Vec3(1, 1, 1));

	// register material
	// meld decals don't project a material, the default one is only there to keep material dependent code paths valid
	if (m_meld && (!properties.m_pMaterialName || !properties.m_pMaterialName[0]))
		m_pMaterial = GetMatMan()->GetDefaultMaterial();
	else
		m_pMaterial = GetMatMan()->LoadMaterial(properties.m_pMaterialName, false);

	// copy decal properties
	m_decalProperties = properties;
	m_decalProperties.m_pMaterialName = 0; // reset this as it's assumed to be a temporary pointer only, refer to m_materialID to get material

	// request update
	m_updateRequested = true;

	bool bForced = 0;

	// TOOD: Revive support for planar decals in new pipeline
	if (properties.m_deferred || m_meld || (GetCVars()->e_DecalsDeferredStatic
	                              /*&& (m_decalProperties.m_projectionType != SDecalProperties::ePlanar && m_decalProperties.m_projectionType != SDecalProperties::eProjectOnTerrain)*/))
	{
		m_decalProperties.m_projectionType = SDecalProperties::ePlanar;
		m_decalProperties.m_deferred = true;
	}

	if (GetCVars()->e_DecalsForceDeferred)
	{
		if (CheckForceDeferred())
			bForced = true;
	}

	// set matrix
	m_Matrix.SetRotation33(m_decalProperties.m_explicitRightUpFront);
	Matrix33 matScale;
	if (bForced && !properties.m_deferred)
		matScale.SetScale(Vec3(properties.m_radius, properties.m_radius, properties.m_radius * 0.05f));
	else
		matScale.SetScale(Vec3(properties.m_radius, properties.m_radius, properties.m_radius * properties.m_depth));

	m_Matrix = m_Matrix * matScale;
	m_Matrix.SetTranslation(properties.m_pos);

	if (m_meld)
	{
		// meld decals are rotated and scaled in place, so the bounds can't wait for a position change
		m_WSBBox = GetMeldBBox();
		m_meldDirty = true;
		if (GetParent())
			Get3DEngine()->RegisterEntity(this);
	}

	bool hasPhys = false;
	if (m_pMaterial && m_pMaterial->GetSurfaceTypeId() &&
	    (properties.m_projectionType == SDecalProperties::eProjectOnTerrainAndStaticObjects || properties.m_projectionType == SDecalProperties::eProjectOnTerrain))
	{
		IGeometry* pGeom = 0;
		IGeomManager* pGeoman = gEnv->pPhysicalWorld->GetGeomManager();
		const float thickness = 0.01f;
		geom_world_data gwd[2];
		gwd[0].offset = m_Matrix.GetTranslation();
		gwd[0].v = m_Matrix.TransformVector(Vec3(0, 0, 1)).GetNormalized();
		primitives::cylinder cyl;

		Vec2_tpl<uint16> sz;
		int* idAtlas;
		if (m_pMaterial->GetFlags() & MTL_FLAG_TRACEABLE_TEXTURE && m_pMaterial->GetShaderItem().m_pShaderResources)
			if (SEfResTexture* pTex = m_pMaterial->GetShaderItem().m_pShaderResources->GetTexture(EFTT_DIFFUSE))
				if (ITexture* pITex = pTex->m_Sampler.m_pITex)
					if (ColorB* data = (ColorB*)pITex->GetLowResSystemCopy(sz.x, sz.y, &idAtlas))
					{
						const int lp = 5;
						Vec2i szKrn((int)sz.x / lp, (int)sz.y / lp), rszKrn((1 << 23) / szKrn.x, (1 << 23) / szKrn.y);
						Vec2 rsz(1.0f / sz.x, 1.0f / sz.y);

						auto RunningSum = [](uint8* psrc, uint8* pdst, int stride, int w, int wk, int rwk, int rwkShift)
						{
							int i, sum;
							uint8* p0 = psrc, * p1 = psrc;
							for (i = 0, sum = 0; i*2 < wk + 1; sum += *p1, p1 += stride, ++i)
								;
							for (; i < wk; sum += *p1, p1 += stride, pdst += stride, ++i)
								*pdst = sum * rwk >> rwkShift;
							for (; i < w; (sum += *p1) -= *p0, p0 += stride, p1 += stride, pdst += stride, ++i)
								*pdst = sum * rwk >> rwkShift;
							for (; i*2 < w * 2 + wk; sum -= *p0, p0 += stride, pdst += stride, ++i)
								*pdst = sum * rwk >> rwkShift;
						};

						uint8* buf0 = new uint8[sz.x * sz.y], * buf1 = new uint8[sz.x * sz.y], * buf2 = new uint8[sz.x * sz.y];
						for (int i = sz.x * sz.y - 1; i >= 0; i--)
							buf0[i] = data[i].a;
						for (int iy = 0; iy < sz.y; iy++)	// low-pass along x
							RunningSum(buf0 + iy * sz.x, buf1 + iy * sz.x, 1, sz.x, szKrn.x, rszKrn.x, 23);
						for (int ix = 0; ix < sz.x; ix++)	// low-pass along y, set to 1 if resulting alpha>0.5
							RunningSum(buf1 + ix, buf0 + ix, sz.x, sz.y, szKrn.y, rszKrn.y, 23 + 7);
						for (int iy = 0; iy < sz.y; iy++)	// count neighbors (+self) along x
							RunningSum(buf0 + iy * sz.x, buf1 + iy * sz.x, 1, sz.x, 3, 1, 0);
						for (int ix = 0; ix < sz.x; ix++)	// ..repeat along y
							RunningSum(buf1 + ix, buf2 + ix, sz.x, sz.y, 3, 1, 0);
						int nVtx = 0;
						for (int i = sz.x * sz.y - 1; i >= 0; nVtx += buf0[i] & isneg((int)buf2[i] - 6), i--)
							;	// count filled points with less than 5 filled neighbors
						ptitem2d* pts = new ptitem2d[nVtx];
						for (int iy = 0, i = 0, j = 0; iy < sz.y; iy++)
							for (int ix = 0; ix < sz.x; ix++, i++)
								if (buf0[i] && buf2[i] < 6)
									pts[j++].pt.set((ix + 0.5f) * 2 * rsz.x - 1, 1 - (iy + 0.5f) * 2 * rsz.y);

						edgeitem* edges = new edgeitem[nVtx * 2], * pedge;
						int nEdges = gEnv->pPhysicalWorld->GetPhysUtils()->qhull2d(pts, nVtx, edges, 16);
						for (pedge = edges; nEdges && !pedge->next; pedge++)
							;
						Vec3* vtx = new Vec3[nEdges * 2];
						Vec3_tpl<uint16>* tri = new Vec3_tpl<uint16>[(nEdges - 1) * 4];
						for (int i = 0; i < nEdges; i++, pedge = pedge->next)
						{
							Vec3 pt = m_Matrix.TransformVector(Vec3(pedge->pvtx->pt));
							vtx[i] = pt - gwd[0].v * thickness;
							vtx[i + nEdges] = pt + gwd[0].v * thickness;
						}
						for (int i = 0; i < nEdges - 2; i++)
						{
							tri[i].Set(0, i + 2, i + 1);
							tri[i + nEdges - 2].Set(nEdges, nEdges + i + 1, nEdges + i + 2);
						}
						for (int i = 0; i < nEdges; i++)
						{
							int i1 = i + 1 & (i + 1 - nEdges) >> 31;
							tri[(nEdges - 2) * 2 + i * 2].Set(i, i1, i + nEdges);
							tri[(nEdges - 2) * 2 + i * 2 + 1].Set(nEdges + i1, nEdges + i, i1);
						}
						pGeom = pGeoman->CreateMesh(vtx, &tri[0].x, 0, 0, (nEdges - 1) * 4, mesh_SingleBB | mesh_no_filter | mesh_no_vtx_merge, 0);

						delete[] tri, delete[] vtx, delete[] edges, delete[] pts;
						delete[] buf2, delete[] buf1, delete[] buf0;
					}

		if (!pGeom)
		{
			cyl.center.zero();
			cyl.axis = gwd[0].v;
			cyl.hh = thickness;
			cyl.r = m_Matrix.TransformVector(Vec3(1, 0, 0)).len();
			pGeom = pGeoman->CreatePrimitive(primitives::cylinder::type, &cyl);
		}
		phys_geometry* pgeom = pGeoman->RegisterGeometry(pGeom, m_pMaterial->GetSurfaceType()->GetId());
		pGeom->Release();
		--pgeom->nRefCount;

		primitives::box bbox;
		pGeom->GetBBox(&bbox);
		Matrix33 Rabs;
		Vec3 center = gwd[0].offset + bbox.center, size = (Rabs = bbox.Basis.T()).Fabs() * bbox.size;
		IPhysicalEntity* pentBuf[16], ** pents = pentBuf;
		int useStatics = properties.m_projectionType == SDecalProperties::eProjectOnTerrainAndStaticObjects;
		int nEnts = gEnv->pPhysicalWorld->GetEntitiesInBox(center - size, center + size, pents, ent_terrain | ent_static & - useStatics, 16);
		float t[2] = { 0, 0 }, tmax = m_Matrix.TransformVector(Vec3(0, 0, 1)).len();

		pe_status_pos sp;
		for (int i = 0; i < nEnts; i++)
			for (sp.ipart = 0; pents[i]->GetStatus(&sp); sp.ipart++)
				if (sp.flagsOR & geom_colltype0)
				{
					gwd[1].R = Matrix33(sp.q);
					gwd[1].offset = sp.pos;
					gwd[1].scale = sp.scale;
					for (int j = 0; j < 2; j++)
					{
						geom_contact* pcont;
						if (pGeom->Intersect(sp.pGeom, gwd, gwd + 1, 0, pcont))
							t[j] = min(tmax, max(t[j], (float)pcont->t));
						gwd[0].v.Flip();
					}
				}
		if (pGeom->GetType() == GEOM_TRIMESH)
		{
			mesh_data* md = (mesh_data*)pGeom->GetData();
			for (int i = 0; i*2 < md->nVertices; i++)
			{
				md->pVertices[i] -= gwd[0].v * t[0];
				md->pVertices[i + (md->nVertices >> 1)] += gwd[0].v * t[1];
			}
			pGeom->SetData(md);
		}
		else
		{
			cyl.hh += (t[0] + t[1]) * 0.5f;
			cyl.center += gwd[0].v * ((t[1] - t[0]) * 0.5f);
			pGeom->SetData(&cyl);
		}

		pe_params_pos pp;
		pp.pos = gwd[0].offset;
		pe_params_flags pf;
		pf.flagsOR = pef_disabled; // disabled ents are moved to the end of the cell list - needed to check mat updates the last
		if (!m_physEnt)
			m_physEnt = gEnv->pPhysicalWorld->CreatePhysicalEntity(PE_STATIC, &pf);
		pe_action_remove_all_parts arap;
		m_physEnt->Action(&arap);
		m_physEnt->SetParams(&pp);
		pe_geomparams gp;
		gp.flags = geom_mat_substitutor;
		gp.flagsCollider = 1 + useStatics * 2;
		m_physEnt->AddGeometry(pgeom, &gp);
		pf.flagsAND = ~pef_traceable;
		m_physEnt->SetParams(&pf);
		pf.flagsOR = pef_traceable;
		m_physEnt->SetParams(&pf); // triggers list update according to pef_disabled
		hasPhys = true;
	}
	if (m_physEnt && !hasPhys)
	{
		gEnv->pPhysicalWorld->DestroyPhysicalEntity(m_physEnt);
		m_physEnt = 0;
	}
}

IRenderNode* CDecalRenderNode::Clone() const
{
	CDecalRenderNode* pDestDecal = new CDecalRenderNode();

	// CDecalRenderNode member vars
	pDestDecal->m_pos = m_pos;
	pDestDecal->m_localBounds = m_localBounds;
	pDestDecal->m_pMaterial = m_pMaterial;
	pDestDecal->m_pOverrideMaterial = m_pOverrideMaterial;
	pDestDecal->m_updateRequested = true;
	pDestDecal->m_decalProperties = m_decalProperties;
	pDestDecal->m_WSBBox = m_WSBBox;
	pDestDecal->m_Matrix = m_Matrix;
	pDestDecal->m_nLayerId = m_nLayerId;
	pDestDecal->SetMeldProperties(m_meld ? &m_meldProperties : nullptr);

	//IRenderNode member vars
	//	We cannot just copy over due to issues with the linked list of IRenderNode objects
	CopyIRenderNodeData(pDestDecal);

	return pDestDecal;
}

void CDecalRenderNode::SetMatrix(const Matrix34& mat)
{
	Vec3 translation = mat.GetTranslation();
	if (m_pos == translation)
		return;

	m_pos = translation;
	m_Matrix.SetTranslation(translation);

	if (m_decalProperties.m_projectionType == SDecalProperties::ePlanar && !m_meld)
		m_WSBBox.SetTransformedAABB(m_Matrix, AABB(-Vec3(1, 1, 0.5f), Vec3(1, 1, 0.5f)));
	else
		m_WSBBox.SetTransformedAABB(m_Matrix, AABB(-Vec3(1, 1, 1), Vec3(1, 1, 1)));

	if (m_meld)
		m_WSBBox = GetMeldBBox();

	Get3DEngine()->RegisterEntity(this);
}

void CDecalRenderNode::SetMatrixFull(const Matrix34& mat)
{
	if (m_Matrix == mat)
		return;

	m_Matrix = mat;
	m_pos = mat.GetTranslation();

	if (m_decalProperties.m_projectionType == SDecalProperties::ePlanar && !m_meld)
		m_WSBBox.SetTransformedAABB(m_Matrix, AABB(-Vec3(1, 1, 0.5f), Vec3(1, 1, 0.5f)));
	else
		m_WSBBox.SetTransformedAABB(m_Matrix, AABB(-Vec3(1, 1, 1), Vec3(1, 1, 1)));

	if (m_meld)
		m_WSBBox = GetMeldBBox();
}

const char* CDecalRenderNode::GetEntityClassName() const
{
	return "Decal";
}

const char* CDecalRenderNode::GetName() const
{
	return "Decal";
}

void CDecalRenderNode::Render(const SRendParams& rParam, const SRenderingPassInfo& passInfo)
{
	FUNCTION_PROFILER_3DENGINE;

	DBG_LOCK_TO_THREAD(this);

	if (!passInfo.RenderDecals())
		return; // false;

	// Calculate distance fading once as it's the same for
	// all decals belonging to this node, regardless of type
	float fDistFading = SATURATE((1.f - rParam.fDistance / m_fWSMaxViewDist) * DIST_FADING_FACTOR);

	if (m_meld)
	{
		RenderMeld(rParam, passInfo);
		return;
	}

	if (m_decalProperties.m_deferred)
	{
		if (passInfo.IsShadowPass())
			return; // otherwise causing flickering with GI

		SDeferredDecal newItem;
		newItem.fAlpha = fDistFading;
		newItem.pMaterial = m_pOverrideMaterial ? m_pOverrideMaterial : m_pMaterial;
		newItem.projMatrix = m_Matrix;
		newItem.nSortOrder = m_decalProperties.m_sortPrio;
		newItem.nFlags = DECAL_STATIC;
		GetRenderer()->EF_AddDeferredDecal(newItem, passInfo);
		return;
	}

	// update last rendered frame id
	m_nLastRenderedFrameId = passInfo.GetMainFrameID();

	bool bUpdateAABB = m_updateRequested;

	if (passInfo.IsGeneralPass())
		ProcessUpdateRequest();

	float waterLevel(m_p3DEngine->GetWaterLevel());
	for (size_t i(0); i < m_decals.size(); ++i)
	{
		CDecal* pDecal(m_decals[i]);
		if (pDecal && 0 != pDecal->m_pMaterial)
		{
			pDecal->m_vAmbient.x = rParam.AmbientColor.r;
			pDecal->m_vAmbient.y = rParam.AmbientColor.g;
			pDecal->m_vAmbient.z = rParam.AmbientColor.b;
			bool bAfterWater = CObjManager::IsAfterWater(pDecal->m_vWSPos, passInfo.GetCamera().GetPosition(), passInfo, waterLevel);
			pDecal->Render(0, bAfterWater, fDistFading, rParam.fDistance, passInfo);
		}
	}

	// terrain decal meshes are created only during rendering so only after that bbox can be computed
	if (bUpdateAABB)
		UpdateAABBFromRenderMeshes();

	//	return true;
}

IPhysicalEntity* CDecalRenderNode::GetPhysics() const
{
	return 0;
}

void CDecalRenderNode::SetPhysics(IPhysicalEntity*)
{
}

void CDecalRenderNode::SetMaterial(IMaterial* pMat)
{
	m_pOverrideMaterial = pMat;

	for (size_t i(0); i < m_decals.size(); ++i)
	{
		CDecal* pDecal(m_decals[i]);
		if (pDecal)
			pDecal->m_pMaterial = m_pOverrideMaterial ? m_pOverrideMaterial : m_pMaterial;
	}

	//special check for def decals forcing
	if (GetCVars()->e_DecalsForceDeferred)
	{
		CheckForceDeferred();
	}

}

void CDecalRenderNode::Precache()
{
	ProcessUpdateRequest();
}

void CDecalRenderNode::GetMemoryUsage(ICrySizer* pSizer) const
{
	SIZER_COMPONENT_NAME(pSizer, "DecalNode");
	pSizer->AddObject(this, sizeof(*this));
	pSizer->AddObject(m_decals);
}

void CDecalRenderNode::CleanUpOldDecals()
{
	if (m_nLastRenderedFrameId != 0 && // was rendered at least once
	    (int)GetRenderer()->GetFrameID(false) > (int)m_nLastRenderedFrameId + GetCVars()->e_DecalsMaxValidFrames)
	{
		DeleteDecals();
		m_nLastRenderedFrameId = 0;
		m_updateRequested = true; // make sure if rendered again, that the decal is recreated
	}
}

void CDecalRenderNode::OffsetPosition(const Vec3& delta)
{
	if (m_pTempData) m_pTempData->OffsetPosition(delta);
	m_pos += delta;
	m_WSBBox.Move(delta);
	m_Matrix.SetTranslation(m_Matrix.GetTranslation() + delta);
}

float CDecalRenderNode::GetMaxViewDist() const
{
	float fMatScale = m_Matrix.GetColumn0().GetLength();

	if (GetMinSpecFromRenderNodeFlags(m_dwRndFlags) == CONFIG_DETAIL_SPEC)
		return max(GetCVars()->e_ViewDistMin, fMatScale * 0.75f * GetCVars()->e_ViewDistRatioDetail * GetViewDistRatioNormilized());

	return(max(GetCVars()->e_ViewDistMin, fMatScale * 0.75f * GetCVars()->e_ViewDistRatio * GetViewDistRatioNormilized()));
}

Vec3 CDecalRenderNode::GetPos(bool bWorldOnly) const
{
	return m_pos;
}

IMaterial* CDecalRenderNode::GetMaterial(Vec3* pHitPos) const
{
	return m_pOverrideMaterial ? m_pOverrideMaterial : m_pMaterial;
}

//////////////////////////////////////////////////////////////////////////
// Meld decal
//
// Makes the models inside its box look like one piece around the lines where they intersect. It works like the
// soft depth test of the terrain layers (%SOFT_DEPTH_TEST in Terrain.cfx), with every model in the role of the terrain:
//
// The triangles of the models inside the box are copied and drawn again, where they are, as an overlay into the
// G-buffer, with the material and the texture coordinates of their model. The shader of the overlay (MeldDecal.cfx,
// Illum with a soft depth test) depth tests them as if they were closer to the camera, so they also cover what lies up
// to the blend distance in front of them, and fades them by how close the two surfaces are. So the part of a model
// which is buried in another model shows through the surface of that model: fully at the intersection line, not at all
// one blend distance away from it. No geometry is moved or made up, and where nothing intersects nothing changes.
//
//   box of the decal      - where this happens. The overlay fades out towards the sides of the box.
//   blend distance        - how far from the intersection line the materials reach into each other
//   rotation of the decal - only the shares of the models: the one whose surfaces are more parallel to the decal gets
//                           more. At an intersection line both sides show the same mix, by these shares.
//
// A copy also covers the model it was copied from, where it draws the same material over itself. The alpha of the
// layers is set with that in mind (see BuildMeldLayers), which is why the overlay has to look exactly like the model.
//////////////////////////////////////////////////////////////////////////

namespace
{
CryCriticalSection             g_meldNodesLock;
std::vector<CDecalRenderNode*> g_meldNodes;

const char*  kMeldShaderName   = "MeldDecal";
const int    kMeldTessellation = 16;     // cells per axis of the box the triangles are cut into, so that big triangles can fade out too
const size_t kMeldMaxSources   = 4;
const size_t kMeldMaxVertices  = 200000; // limit for the geometry copied by one decal

struct SMeldVertex
{
	Vec3  pos;        // relative to the center of the decal
	Vec3  local;      // in the unit box of the decal
	Vec3  normal;     // world space
	Vec3  tangent;    // world space
	Vec3  bitangent;  // world space
	Vec2  uv;         // of the source mesh
	Vec3  color;      // vertex color of the source mesh if its material uses it, white otherwise
	int16 reflection; // sign of the tangent frame
};

typedef std::vector<SMeldVertex> TMeldPolygon;

struct SMeldScratch
{
	TMeldPolygon polyA, polyB;
	TMeldPolygon slab[3], cell[3];
};

// Triangles of one material of a model
struct SMeldPiece
{
	IMaterial*               pMaterial;      // of the model
	IMaterial*               pLayerMaterial; // its overlay variant
	std::vector<SMeldVertex> triangles;      // cut to the box and its grid, 3 vertices each
};

// One model inside the box
struct SMeldSource
{
	std::vector<SMeldPiece> pieces;
	float                   facingArea = 0.0f; // area of its surfaces as seen from the decal
	float                   weight = 0.0f;
};

// Keeps the part of the convex polygon where sign * vertex.local[axis] <= limit
void ClipMeldPolygon(const TMeldPolygon& in, TMeldPolygon& out, int axis, float sign, float limit)
{
	out.clear();

	const size_t count = in.size();
	for (size_t i = 0; i < count; ++i)
	{
		const SMeldVertex& a = in[i];
		const SMeldVertex& b = in[(i + 1) % count];
		const float da = sign * a.local[axis] - limit;
		const float db = sign * b.local[axis] - limit;

		if (da <= 0.0f)
			out.push_back(a);

		if ((da < 0.0f && db > 0.0f) || (da > 0.0f && db < 0.0f))
		{
			const float t = da / (da - db);
			SMeldVertex v;
			v.pos = a.pos + (b.pos - a.pos) * t;
			v.local = a.local + (b.local - a.local) * t;
			v.normal = a.normal + (b.normal - a.normal) * t;
			v.tangent = a.tangent + (b.tangent - a.tangent) * t;
			v.bitangent = a.bitangent + (b.bitangent - a.bitangent) * t;
			v.uv = a.uv + (b.uv - a.uv) * t;
			v.color = a.color + (b.color - a.color) * t;
			v.reflection = a.reflection;
			out.push_back(v);
		}
	}
}

// Cuts a convex polygon along the cells of the grid of the box, one axis after the other, and appends the triangles
void SplitMeldPolygon(const TMeldPolygon& poly, int axis, std::vector<SMeldVertex>& out, SMeldScratch& scratch)
{
	if (axis == 3)
	{
		for (size_t i = 1; i + 1 < poly.size(); ++i)
		{
			out.push_back(poly[0]);
			out.push_back(poly[i]);
			out.push_back(poly[i + 1]);
		}
		return;
	}

	float vMin = poly[0].local[axis];
	float vMax = vMin;
	for (size_t i = 1; i < poly.size(); ++i)
	{
		vMin = min(vMin, poly[i].local[axis]);
		vMax = max(vMax, poly[i].local[axis]);
	}

	// the small margin keeps a polygon which ends on the side of a cell out of the next cell
	const float cellSize = 2.0f / kMeldTessellation;
	const int c0 = clamp_tpl(int(floorf((vMin + 1.0f) / cellSize + 0.001f)), 0, kMeldTessellation - 1);
	const int c1 = clamp_tpl(int(floorf((vMax + 1.0f) / cellSize - 0.001f)), c0, kMeldTessellation - 1);

	if (c0 == c1)
	{
		SplitMeldPolygon(poly, axis + 1, out, scratch);
		return;
	}

	for (int c = c0; c <= c1; ++c)
	{
		const float low = -1.0f + c * cellSize;
		ClipMeldPolygon(poly, scratch.slab[axis], axis, 1.0f, low + cellSize);
		ClipMeldPolygon(scratch.slab[axis], scratch.cell[axis], axis, -1.0f, -low);

		if (scratch.cell[axis].size() >= 3)
			SplitMeldPolygon(scratch.cell[axis], axis + 1, out, scratch);
	}
}

// Cuts a triangle to the box and to its grid, appends the resulting triangles
void TessellateMeldTriangle(const SMeldVertex* pTriangle, std::vector<SMeldVertex>& out, SMeldScratch& scratch)
{
	TMeldPolygon& polyA = scratch.polyA;
	TMeldPolygon& polyB = scratch.polyB;

	polyA.assign(pTriangle, pTriangle + 3);

	for (int axis = 0; axis < 3; ++axis)
	{
		ClipMeldPolygon(polyA, polyB, axis, 1.0f, 1.0f);
		ClipMeldPolygon(polyB, polyA, axis, -1.0f, 1.0f);
		if (polyA.size() < 3)
			return;
	}

	SplitMeldPolygon(polyA, 0, out, scratch);
}

// 1 in the inner part of the box, going down to 0 at its sides
float GetMeldFade(const Vec3& local, float border)
{
	const float inner = 1.0f - border;
	const Vec3 q(max(fabsf(local.x) - inner, 0.0f), max(fabsf(local.y) - inner, 0.0f), max(fabsf(local.z) - inner, 0.0f));
	const float t = clamp_tpl(q.GetLength() / border, 0.0f, 1.0f);
	return 1.0f - t * t * (3.0f - 2.0f * t);
}

// Tells if a flag of the shader's .ext file is set for this material
bool HasMeldShaderFlag(const SShaderItem& shaderItem, const char* szFlag)
{
	SShaderGen* pShaderGen = shaderItem.m_pShader ? shaderItem.m_pShader->GetGenerationParams() : nullptr;
	if (!pShaderGen)
		return false;

	const uint64 maskGen = shaderItem.m_pShader->GetGenerationMask();
	for (uint32 i = 0; i < pShaderGen->m_BitMask.size(); ++i)
	{
		const SShaderGenBit* pBit = pShaderGen->m_BitMask[i];
		if ((maskGen & pBit->m_Mask) && !stricmp(pBit->m_ParamName.c_str(), szFlag))
			return true;
	}

	return false;
}

// Copies the triangles of a render mesh which are inside the box
void AddMeldRenderMesh(IRenderMesh* pRenderMesh, const Matrix34& meshToRel, const Matrix33& relToLocal, IMaterial* pMaterial, SMeldSource& source, size_t& vertexCount, SMeldScratch& scratch)
{
	if (!pRenderMesh || !pMaterial)
		return;

	pRenderMesh->LockForThreadAccess();

	int posStride = 0, tangentStride = 0, uvStride = 0, colorStride = 0;
	const byte* pPositions = pRenderMesh->GetPosPtr(posStride, FSL_READ);
	const byte* pUVs = pRenderMesh->GetUVPtr(uvStride, FSL_READ);
	const byte* pColors = pRenderMesh->GetColorPtr(colorStride, FSL_READ);
	vtx_idx* pIndices = pRenderMesh->GetIndexPtr(FSL_READ);
	byte* pTangents = pRenderMesh->GetTangentPtr(tangentStride, FSL_READ);

	if (pPositions && pUVs && pIndices && pTangents)
	{
		TRenderChunkArray& chunks = pRenderMesh->GetChunks();
		for (int chunkId = 0, chunkCount = chunks.size(); chunkId < chunkCount && vertexCount < kMeldMaxVertices; ++chunkId)
		{
			const CRenderChunk& chunk = chunks[chunkId];
			if (chunk.m_nMatFlags & MTL_FLAG_NODRAW)
				continue;

			IMaterial* pSubMaterial = pMaterial->GetSafeSubMtl(chunk.m_nMatID);
			if (!pSubMaterial)
				continue;

			const SShaderItem& shaderItem = pSubMaterial->GetShaderItem();
			if (!shaderItem.m_pShader || !shaderItem.m_pShaderResources)
				continue;

			if (shaderItem.m_pShader->GetFlags() & (EF_NODRAW | EF_DECAL))
				continue;

			// the overlay always multiplies by the vertex color, so it gets the one of the mesh only if the model uses it
			const bool bVertexColors = pColors && HasMeldShaderFlag(shaderItem, "%VERTCOLORS");

			// index, not pointer: the pieces can move when one is added
			int pieceId = -1;

			const int lastIndex = chunk.nFirstIndexId + chunk.nNumIndices;
			for (int i = chunk.nFirstIndexId; i + 2 < lastIndex && vertexCount < kMeldMaxVertices; i += 3)
			{
				SMeldVertex triangle[3];

				for (int v = 0; v < 3; ++v)
				{
					triangle[v].pos = meshToRel.TransformPoint(*(const Vec3*)&pPositions[posStride * pIndices[i + v]]);
					triangle[v].local = relToLocal * triangle[v].pos;
				}

				// all of it beyond one side of the box
				bool bOutside = false;
				for (int axis = 0; axis < 3; ++axis)
				{
					const float a = triangle[0].local[axis], b = triangle[1].local[axis], c = triangle[2].local[axis];
					bOutside |= (a > 1.0f && b > 1.0f && c > 1.0f) || (a < -1.0f && b < -1.0f && c < -1.0f);
				}

				if (bOutside)
					continue;

				for (int v = 0; v < 3; ++v)
				{
					const vtx_idx index = pIndices[i + v];
					const SPipTangents& basis = *(const SPipTangents*)&pTangents[tangentStride * index];

					Vec3 tangent, bitangent, normal;
					basis.GetTBN(tangent, bitangent, normal);

					triangle[v].normal = meshToRel.TransformVector(normal).GetNormalizedSafe(Vec3(0, 0, 1));
					triangle[v].tangent = meshToRel.TransformVector(tangent).GetNormalizedSafe(Vec3(1, 0, 0));
					triangle[v].bitangent = meshToRel.TransformVector(bitangent).GetNormalizedSafe(Vec3(0, 1, 0));
					triangle[v].reflection = basis.GetR();
					triangle[v].uv = *(const Vec2*)&pUVs[uvStride * index];
					triangle[v].color = Vec3(1.0f, 1.0f, 1.0f);

					if (bVertexColors)
					{
						const UCol& color = *(const UCol*)&pColors[colorStride * index];
						triangle[v].color = Vec3(color.bcolor[0], color.bcolor[1], color.bcolor[2]) * (1.0f / 255.0f);
					}
				}

				if (pieceId < 0)
				{
					for (size_t n = 0; n < source.pieces.size(); ++n)
					{
						if (source.pieces[n].pMaterial == pSubMaterial)
							pieceId = int(n);
					}

					if (pieceId < 0)
					{
						SMeldPiece piece;
						piece.pMaterial = pSubMaterial;
						piece.pLayerMaterial = nullptr;
						source.pieces.push_back(piece);
						pieceId = int(source.pieces.size()) - 1;
					}
				}

				std::vector<SMeldVertex>& triangles = source.pieces[pieceId].triangles;
				const size_t countBefore = triangles.size();
				TessellateMeldTriangle(triangle, triangles, scratch);
				vertexCount += triangles.size() - countBefore;
			}
		}
	}

	pRenderMesh->UnLockForThreadAccess();
}

void SetMeldShaderParam(SShaderItem& shaderItem, const char* szName, float value)
{
	UParamVal paramValue;
	paramValue.m_Float = value;
	SShaderParam::SetParam(szName, &shaderItem.m_pShaderResources->GetParameters(), paramValue);
}

// The parameters of a meld decal which are parameters of the overlay materials
struct SMeldShaderParamValue
{
	const char* szName;
	float       value;
};

const int kMeldShaderParamCount = 6;

void GetMeldShaderParamValues(const SDecalMeldProperties& properties, SMeldShaderParamValue* pValues)
{
	pValues[0] = { "DecalDiffuseOpacity", clamp_tpl(properties.m_diffuse, 0.0f, 1.0f) };
	pValues[1] = { "DecalNormalOpacity", clamp_tpl(properties.m_normal, 0.0f, 1.0f) };
	pValues[2] = { "DecalSpecularOpacity", clamp_tpl(properties.m_specular, 0.0f, 1.0f) };
	pValues[3] = { "DecalAlphaMult", 1.0f };
	pValues[4] = { "DecalFalloff", 1.0f };
	pValues[5] = { "MeldRange", max(properties.m_range, 0.001f) };
}

// Puts them into the resources an overlay material is created from. The material of the model does not have them,
// and a parameter which is not in this list can not be set later: the shader would keep its default.
void AddMeldShaderParams(SInputShaderResources& resources, const SDecalMeldProperties& properties)
{
	SMeldShaderParamValue values[kMeldShaderParamCount];
	GetMeldShaderParamValues(properties, values);

	for (const SMeldShaderParamValue& value : values)
	{
		SShaderParam* pParam = nullptr;
		for (int i = 0; i < resources.m_ShaderParams.size(); ++i)
		{
			if (!stricmp(resources.m_ShaderParams[i].m_Name, value.szName))
				pParam = &resources.m_ShaderParams[i];
		}

		if (!pParam)
		{
			SShaderParam param;
			cry_strcpy(param.m_Name, value.szName);
			resources.m_ShaderParams.push_back(param);
			pParam = &resources.m_ShaderParams[resources.m_ShaderParams.size() - 1];
		}

		pParam->m_Type = eType_FLOAT;
		pParam->m_Value.m_Color[0] = pParam->m_Value.m_Color[1] = pParam->m_Value.m_Color[2] = pParam->m_Value.m_Color[3] = 0.0f;
		pParam->m_Value.m_Float = value.value;
	}
}

// Changes them on an existing overlay material
void SetMeldShaderParams(SShaderItem& shaderItem, const SDecalMeldProperties& properties)
{
	if (!shaderItem.m_pShader || !shaderItem.m_pShaderResources)
		return;

	SMeldShaderParamValue values[kMeldShaderParamCount];
	GetMeldShaderParamValues(properties, values);

	for (const SMeldShaderParamValue& value : values)
		SetMeldShaderParam(shaderItem, value.szName, value.value);

	shaderItem.m_pShaderResources->UpdateConstants(shaderItem.m_pShader);
}
}

void CDecalRenderNode::OnMeldGeometryChanged(const IRenderNode* pNode, const AABB& nodeBBox)
{
	AUTO_LOCK(g_meldNodesLock);

	for (CDecalRenderNode* pDecal : g_meldNodes)
	{
		if (pDecal->m_meldDirty)
			continue;

		// either the node is inside the box now, or it was when the geometry was copied
		if (Overlap::AABB_AABB(pDecal->m_WSBBox, nodeBBox) ||
		    std::find(pDecal->m_meldSourceNodes.begin(), pDecal->m_meldSourceNodes.end(), pNode) != pDecal->m_meldSourceNodes.end())
		{
			pDecal->m_meldDirty = true;
		}
	}
}

void CDecalRenderNode::SetMeldEnabled(bool bEnable)
{
	if (m_meld == bEnable)
		return;

	m_meld = bEnable;

	AUTO_LOCK(g_meldNodesLock);

	if (bEnable)
	{
		g_meldNodes.push_back(this);
	}
	else
	{
		g_meldNodes.erase(std::remove(g_meldNodes.begin(), g_meldNodes.end(), this), g_meldNodes.end());
		m_meldSourceNodes.clear();
		m_meldMaterialCache.clear();
		FreeMeldLayers();
	}
}

void CDecalRenderNode::FreeMeldLayers()
{
	m_meldLayers.clear();
}

// The box of the decal. The overlay is drawn up to the blend distance in front of it.
AABB CDecalRenderNode::GetMeldBBox() const
{
	AABB box;
	box.SetTransformedAABB(m_Matrix, AABB(-Vec3(1, 1, 1), Vec3(1, 1, 1)));
	box.Expand(Vec3(max(m_meldProperties.m_range, 0.0f)));
	return box;
}

// The blend distance and the channel amounts are parameters of the overlay materials
void CDecalRenderNode::UpdateMeldMaterials()
{
	for (auto& entry : m_meldMaterialCache)
	{
		if (entry.second)
			SetMeldShaderParams(entry.second->GetShaderItem(), m_meldProperties);
	}
}

// Returns a variant of the material of a model which can be drawn as the overlay: same textures and parameters, but
// with the MeldDecal shader, blended by vertex alpha like a decal. The variants are kept, creating them is not cheap.
IMaterial* CDecalRenderNode::GetMeldLayerMaterial(IMaterial* pSourceMaterial)
{
	for (const auto& entry : m_meldMaterialCache)
	{
		if (entry.first == pSourceMaterial)
			return entry.second;
	}

	_smart_ptr<IMaterial> pLayerMaterial;
	const char* szReason = "its shader is not Illum";

	IRenderer* pRenderer = GetRenderer();
	const SShaderItem& sourceItem = pSourceMaterial->GetShaderItem();

	const bool bIllum = pRenderer && sourceItem.m_pShader && sourceItem.m_pShaderResources && !stricmp(sourceItem.m_pShader->GetName(), "Illum");

	// The overlay is also drawn over its own model, so it has to look exactly like it
	const bool bLayered = bIllum && (HasMeldShaderFlag(sourceItem, "%BLENDLAYER") || HasMeldShaderFlag(sourceItem, "%DIRTLAYER"));
	if (bLayered)
		szReason = "the overlay can not show its blend layer or dirt layer";

	if (bIllum && !bLayered)
	{
		// MeldDecal is Illum with another Z pass. Its flags are found by name: those of the model's material which it
		// has too, and the two which make it an overlay blended by vertex alpha. Flags it does not have are features
		// which rely on the geometry or the vertex colors of the original mesh.
		uint64 maskGen = 0;
		int overlayFlags = 0;

		if (IShader* pMeldShader = pRenderer->EF_LoadShader(kMeldShaderName, 0, 0))
		{
			SShaderGen* pMeldGen = pMeldShader->GetGenerationParams();
			SShaderGen* pSourceGen = sourceItem.m_pShader->GetGenerationParams();

			if (pMeldGen && !(pMeldShader->GetFlags() & EF_NOTFOUND))
			{
				const uint64 sourceMask = sourceItem.m_pShader->GetGenerationMask();

				for (uint32 i = 0; i < pMeldGen->m_BitMask.size(); ++i)
				{
					const SShaderGenBit* pBit = pMeldGen->m_BitMask[i];
					const char* szParamName = pBit->m_ParamName.c_str();

					if (!stricmp(szParamName, "%VERTCOLORS") || !stricmp(szParamName, "%DECAL"))
					{
						maskGen |= pBit->m_Mask;
						++overlayFlags;
					}
					else if (pSourceGen)
					{
						for (uint32 n = 0; n < pSourceGen->m_BitMask.size(); ++n)
						{
							const SShaderGenBit* pSourceBit = pSourceGen->m_BitMask[n];
							if ((sourceMask & pSourceBit->m_Mask) && !stricmp(szParamName, pSourceBit->m_ParamName.c_str()))
								maskGen |= pBit->m_Mask;
						}
					}
				}
			}

			pMeldShader->Release();
		}

		szReason = "the MeldDecal shader could not be loaded (engine/Shaders/MeldDecal.ext, engine/Shaders/HWScripts/CryFX/MeldDecal.cfx)";

		if (overlayFlags == 2)
		{
			SInputShaderResourcesPtr pInputResources = pRenderer->EF_CreateInputShaderResource(sourceItem.m_pShaderResources);

			// this slot is the opacity map of the decal in the overlay shader, what the model has there is something else
			pInputResources->m_Textures[EFTT_OPACITY].Reset();

			AddMeldShaderParams(*pInputResources, m_meldProperties);

			SShaderItem layerItem = pRenderer->EF_LoadShaderItem(kMeldShaderName, false, 0, pInputResources, maskGen);

			if (layerItem.m_pShader && layerItem.m_pShaderResources && !(layerItem.m_pShader->GetFlags() & EF_NOTFOUND))
			{
				SetMeldShaderParams(layerItem, m_meldProperties);

				CMatInfo* pMatInfo = ((CMatInfo*)pSourceMaterial)->Clone(nullptr);
				pMatInfo->AssignShaderItem(layerItem);
				pLayerMaterial = pMatInfo;
			}
			else
			{
				SAFE_RELEASE(layerItem.m_pShader);
				SAFE_RELEASE(layerItem.m_pShaderResources);
			}
		}
	}

	if (!pLayerMaterial)
		Warning("Meld decal: material '%s' is left out, %s", pSourceMaterial->GetName(), szReason);

	m_meldMaterialCache.push_back(std::make_pair(_smart_ptr<IMaterial>(pSourceMaterial), pLayerMaterial));
	return pLayerMaterial;
}

void CDecalRenderNode::BuildMeldLayers()
{
	FUNCTION_PROFILER_3DENGINE;

	FreeMeldLayers();
	m_meldDirty = false;
	m_meldIncomplete = false;

	const SDecalMeldProperties& properties = m_meldProperties;

	std::vector<const IRenderNode*> sourceNodes;
	std::vector<SMeldSource> sources;

	IRenderer* pRenderer = GetRenderer();
	const Matrix34 localToWorld = m_Matrix;
	const Vec3 center = localToWorld.GetTranslation();
	const Vec3 decalNormal = localToWorld.GetColumn2().GetNormalizedSafe(Vec3(0, 0, 1));

	if (pRenderer && fabs_tpl(localToWorld.Determinant()) > 1e-9f)
	{
		// Everything is done relative to the center of the decal: the copies have to lie exactly on their models
		const Matrix33 relToLocal = Matrix33(localToWorld).GetInverted();

		AABB regionBox;
		regionBox.SetTransformedAABB(localToWorld, AABB(-Vec3(1, 1, 1), Vec3(1, 1, 1)));

		PodArray<IRenderNode*> lstObjects;
		const EERType meshNodeTypes[] = { eERType_Brush, eERType_MovableBrush };
		for (EERType nodeType : meshNodeTypes)
		{
			C3DEngine::GetObjectsByTypeGlobal(lstObjects, nodeType, &regionBox);
			if (GetVisAreaManager())
				GetVisAreaManager()->GetObjectsByType(lstObjects, nodeType, &regionBox);
		}

		SMeldScratch scratch;
		size_t vertexCount = 0;

		for (int i = 0; i < lstObjects.Count(); ++i)
		{
			IRenderNode* pNode = lstObjects[i];
			if (pNode->GetRndFlags() & (ERF_HIDDEN | ERF_COLLISION_PROXY | ERF_RAYCAST_PROXY))
				continue;

			if (!Overlap::AABB_AABB(pNode->GetBBox(), regionBox))
				continue;

			Matrix34A nodeMatrix;
			nodeMatrix.SetIdentity();
			IStatObj* pStatObj = pNode->GetEntityStatObj(0, &nodeMatrix);
			if (!pStatObj)
				continue;

			IMaterial* pNodeMaterial = pNode->GetMaterial();
			if (!pNodeMaterial)
				pNodeMaterial = pStatObj->GetMaterial();

			SMeldSource source;
			bool bHasMesh = false;

			if (IRenderMesh* pRenderMesh = pStatObj->GetRenderMesh())
			{
				Matrix34 meshToRel(nodeMatrix);
				meshToRel.SetTranslation(meshToRel.GetTranslation() - center);
				AddMeldRenderMesh(pRenderMesh, meshToRel, relToLocal, pNodeMaterial, source, vertexCount, scratch);
				bHasMesh = true;
			}

			for (int subObjectId = 0, subObjectCount = pStatObj->GetSubObjectCount(); subObjectId < subObjectCount; ++subObjectId)
			{
				IStatObj::SSubObject* pSubObject = pStatObj->GetSubObject(subObjectId);
				if (!pSubObject || pSubObject->nType != STATIC_SUB_OBJECT_MESH || pSubObject->bHidden || !pSubObject->pStatObj)
					continue;

				if (IRenderMesh* pRenderMesh = pSubObject->pStatObj->GetRenderMesh())
				{
					Matrix34 meshToRel(nodeMatrix * pSubObject->tm);
					meshToRel.SetTranslation(meshToRel.GetTranslation() - center);
					AddMeldRenderMesh(pRenderMesh, meshToRel, relToLocal, pNodeMaterial, source, vertexCount, scratch);
					bHasMesh = true;
				}
			}

			// not streamed in yet: try again later
			if (!bHasMesh)
				m_meldIncomplete = true;

			bool bHasTriangles = false;
			for (const SMeldPiece& piece : source.pieces)
				bHasTriangles |= !piece.triangles.empty();

			if (bHasTriangles)
			{
				sources.push_back(std::move(source));
				sourceNodes.push_back(pNode);
			}
		}

		if (vertexCount >= kMeldMaxVertices)
			Warning("Meld decal at (%.1f, %.1f, %.1f) covers too much geometry, it is incomplete. Make it smaller or split it.", m_pos.x, m_pos.y, m_pos.z);
	}

	{
		AUTO_LOCK(g_meldNodesLock);
		m_meldSourceNodes.swap(sourceNodes);
	}

	if (sources.empty())
		return;

	const float border = clamp_tpl(properties.m_border, 0.01f, 1.0f);
	const float angleInfluence = clamp_tpl(properties.m_angleInfluence, 0.0f, 1.0f);
	const float angleSharpness = max(properties.m_angleSharpness, 0.01f);

	// The weight of a model: how parallel to the decal its surfaces are, as far as they can be seen from the decal
	for (SMeldSource& source : sources)
	{
		float weightSum = 0.0f;

		for (SMeldPiece& piece : source.pieces)
		{
			piece.pLayerMaterial = piece.triangles.empty() ? nullptr : GetMeldLayerMaterial(piece.pMaterial);
			if (!piece.pLayerMaterial)
				continue;

			for (size_t i = 0; i + 2 < piece.triangles.size(); i += 3)
			{
				const SMeldVertex& a = piece.triangles[i];
				const SMeldVertex& b = piece.triangles[i + 1];
				const SMeldVertex& c = piece.triangles[i + 2];

				const float cosAngle = (a.normal + b.normal + c.normal).GetNormalizedSafe(decalNormal).Dot(decalNormal);
				if (cosAngle <= 0.0f)
					continue;

				const float area = (b.pos - a.pos).Cross(c.pos - a.pos).GetLength() * 0.5f;
				const float fade = (GetMeldFade(a.local, border) + GetMeldFade(b.local, border) + GetMeldFade(c.local, border)) * (1.0f / 3.0f);
				const float facingArea = area * fade * cosAngle;

				source.facingArea += facingArea;
				weightSum += facingArea * powf(cosAngle, angleSharpness);
			}
		}

		const float angleWeight = source.facingArea > 1e-8f ? weightSum / source.facingArea : 0.0f;
		source.weight = max(LERP(1.0f, angleWeight, angleInfluence), 0.001f);
	}

	// models without a usable material don't take part
	sources.erase(std::remove_if(sources.begin(), sources.end(), [](const SMeldSource& source)
	{
		for (const SMeldPiece& piece : source.pieces)
		{
			if (piece.pLayerMaterial)
				return false;
		}
		return true;
	}), sources.end());

	if (sources.empty())
		return;

	std::sort(sources.begin(), sources.end(), [](const SMeldSource& a, const SMeldSource& b) { return a.facingArea > b.facingArea; });
	if (sources.size() > kMeldMaxSources)
		sources.resize(kMeldMaxSources);

	// The layers are drawn one over the other, the model with the biggest weight first
	std::stable_sort(sources.begin(), sources.end(), [](const SMeldSource& a, const SMeldSource& b) { return a.weight > b.weight; });

	m_meldOrigin = center;

	const float opacity = clamp_tpl(properties.m_opacity, 0.0f, 1.0f);

	std::vector<SVF_P3F_C4B_T2F> vertices;
	std::vector<SPipTangents> tangents;
	std::vector<vtx_idx> indices;

	float weightSoFar = 0.0f;

	for (size_t sourceId = 0; sourceId < sources.size(); ++sourceId)
	{
		const SMeldSource& source = sources[sourceId];

		// The alpha of a layer is its weight among the layers up to it, so the first one is opaque. At an intersection
		// line all layers of the models meeting there are drawn at full strength, on either side of the line, each over
		// the ones before it: what is left of every model is its share of all weights, the same on both sides.
		// Away from the line only the layer of the visible model itself is left, which changes nothing.
		weightSoFar += source.weight;
		const float layerAlpha = source.weight / weightSoFar;

		for (const SMeldPiece& piece : source.pieces)
		{
			if (!piece.pLayerMaterial)
				continue;

			vertices.clear();
			tangents.clear();
			AABB meshBox(AABB::RESET);

			for (size_t i = 0; i + 2 < piece.triangles.size(); i += 3)
			{
				SVF_P3F_C4B_T2F triangleVertices[3];
				SPipTangents triangleTangents[3];
				float alphaSum = 0.0f;

				for (int v = 0; v < 3; ++v)
				{
					const SMeldVertex& vertex = piece.triangles[i + v];

					// How far from an intersection line the layer reaches is up to the shader
					const float alpha = clamp_tpl(GetMeldFade(vertex.local, border) * layerAlpha * opacity, 0.0f, 1.0f);
					alphaSum += alpha;

					SVF_P3F_C4B_T2F& out = triangleVertices[v];
					out.xyz = vertex.pos;
					out.st = vertex.uv;
					out.color.bcolor[0] = uint8(clamp_tpl(vertex.color.x, 0.0f, 1.0f) * 255.0f + 0.5f);
					out.color.bcolor[1] = uint8(clamp_tpl(vertex.color.y, 0.0f, 1.0f) * 255.0f + 0.5f);
					out.color.bcolor[2] = uint8(clamp_tpl(vertex.color.z, 0.0f, 1.0f) * 255.0f + 0.5f);
					out.color.bcolor[3] = uint8(alpha * 255.0f + 0.5f);
					SwapEndian(out.color.dcolor, eLittleEndian);

					// the tangent frame as the mesh has it: the overlay has to be shaded like its model
					triangleTangents[v] = SPipTangents(vertex.tangent, vertex.bitangent, int16(vertex.reflection < 0 ? -1 : 1));
				}

				if (alphaSum <= 0.004f)
					continue;

				for (int v = 0; v < 3; ++v)
				{
					vertices.push_back(triangleVertices[v]);
					tangents.push_back(triangleTangents[v]);
					meshBox.Add(triangleVertices[v].xyz);
				}
			}

			if (vertices.empty())
				continue;

			indices.resize(vertices.size());
			for (size_t i = 0; i < indices.size(); ++i)
				indices[i] = vtx_idx(i);

			_smart_ptr<IRenderMesh> pRenderMesh = pRenderer->CreateRenderMeshInitialized(
				&vertices[0], int(vertices.size()), EDefaultInputLayouts::P3F_C4B_T2F,
				&indices[0], int(indices.size()), prtTriangleList,
				"MeldDecal", GetName(), eRMT_Static, 1, 0, NULL, NULL, false, true, &tangents[0]);

			if (!pRenderMesh)
				continue;

			pRenderMesh->SetChunk(piece.pLayerMaterial, 0, int(vertices.size()), 0, int(indices.size()), 1.0f);
			pRenderMesh->SetBBox(meshBox.min, meshBox.max);

			SMeldLayer layer;
			layer.pMaterial = piece.pLayerMaterial;
			layer.pRenderMesh = pRenderMesh;
			layer.sortOffset = int(sourceId);
			m_meldLayers.push_back(layer);
		}
	}
}

void CDecalRenderNode::RenderMeld(const SRendParams& rParam, const SRenderingPassInfo& passInfo)
{
	if (passInfo.IsShadowPass())
		return;

	if (passInfo.IsGeneralPass())
	{
		const uint32 frameId = passInfo.GetMainFrameID();

		if (m_meldIncomplete && frameId >= m_meldRetryFrameId)
			m_meldDirty = true;

		if (m_meldDirty)
		{
			BuildMeldLayers();
			m_meldRetryFrameId = frameId + 30;
		}
	}

	for (const SMeldLayer& layer : m_meldLayers)
	{
		CRenderObject* pObj = GetIdentityCRenderObject(passInfo);
		if (!pObj)
			return;

		pObj->SetMatrix(Matrix34::CreateTranslationMat(m_meldOrigin));
		pObj->m_ObjFlags |= FOB_TRANS_TRANSLATE | FOB_DECAL | FOB_INSHADOW;
		pObj->m_ObjFlags |= FOB_ALLOW_TERRAIN_LAYER_BLEND | FOB_ALLOW_DECAL_BLEND;
		pObj->m_fDistance = rParam.fDistance;
		pObj->SetAmbientColor(rParam.AmbientColor);
		pObj->m_nSort = m_decalProperties.m_sortPrio + layer.sortOffset; // the copies of the models have to be drawn in their order

		layer.pRenderMesh->AddRenderElements(layer.pMaterial, pObj, passInfo, EFSLIST_GENERAL, 1);
	}
}
