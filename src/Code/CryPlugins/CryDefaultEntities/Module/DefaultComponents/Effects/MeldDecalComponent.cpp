#include "StdAfx.h"
#include "MeldDecalComponent.h"

#include <Cry3DEngine/IRenderNode.h>
#include <CryRenderer/IRenderAuxGeom.h>

namespace Cry
{
namespace DefaultComponents
{
void CMeldDecalComponent::Register(Schematyc::CEnvRegistrationScope& componentScope)
{
}

void CMeldDecalComponent::Initialize()
{
	Spawn();
}

void CMeldDecalComponent::ProcessEvent(const SEntityEvent& event)
{
	switch (event.event)
	{
	case ENTITY_EVENT_XFORM:
	case ENTITY_EVENT_COMPONENT_PROPERTY_CHANGED:
		{
			Spawn();
		}
		break;
	}
}

Cry::Entity::EventFlags CMeldDecalComponent::GetEventMask() const
{
	Cry::Entity::EventFlags bitFlags = ENTITY_EVENT_XFORM;
	bitFlags |= ENTITY_EVENT_COMPONENT_PROPERTY_CHANGED;

	return bitFlags;
}

void CMeldDecalComponent::Spawn()
{
	const int32 slotId = GetOrMakeEntitySlotId();
	IDecalRenderNode* pRenderNode = static_cast<IDecalRenderNode*>(m_pEntity->GetSlotRenderNode(slotId));
	if (pRenderNode == nullptr)
	{
		pRenderNode = static_cast<IDecalRenderNode*>(gEnv->p3DEngine->CreateRenderNode(eERType_Decal));
	}

	bool bSelected, bHighlighted;
	m_pEntity->GetEditorObjectInfo(bSelected, bHighlighted);

	uint64 renderFlags = ERF_PROCEDURAL;

	if (bSelected)
	{
		renderFlags |= ERF_SELECTED;
	}

	if (m_pEntity->IsHidden())
	{
		renderFlags |= ERF_HIDDEN;
	}

	pRenderNode->SetRndFlags(renderFlags);

	const Matrix34& slotTransform = m_pEntity->GetSlotWorldTM(slotId);

	SDecalProperties decalProperties;
	decalProperties.m_projectionType = SDecalProperties::ePlanar;
	decalProperties.m_pos = slotTransform.TransformPoint(Vec3(0, 0, 0));
	decalProperties.m_normal = slotTransform.TransformVector(Vec3(0, 0, 1));
	decalProperties.m_pMaterialName = nullptr;  // meld decals use the materials of the models under them
	decalProperties.m_radius = 1.0f;
	decalProperties.m_explicitRightUpFront = Matrix33(slotTransform);  // keeps the scale: the box of the decal is the unit box in this transform
	decalProperties.m_sortPrio = 0;
	decalProperties.m_deferred = true;
	decalProperties.m_depth = 1.0f;

	SDecalMeldProperties meldProperties;
	meldProperties.m_opacity = m_opacity;
	meldProperties.m_range = max(m_range.value, 0.001f);
	meldProperties.m_border = max(m_border.value, 0.01f);
	meldProperties.m_angleInfluence = m_angleInfluence;
	meldProperties.m_angleSharpness = max(m_angleSharpness.value, 0.05f);
	meldProperties.m_diffuse = m_diffuseOpacity;
	meldProperties.m_normal = m_normalOpacity;
	meldProperties.m_specular = m_specularOpacity;

	// has to come first: SetDecalProperties() sets up material, matrix and bounds according to it
	pRenderNode->SetMeldProperties(&meldProperties);
	pRenderNode->SetDecalProperties(decalProperties);
	pRenderNode->SetMatrix(slotTransform);

	m_pEntity->SetSlotRenderNode(slotId, pRenderNode);
}

void CMeldDecalComponent::Remove()
{
	FreeEntitySlot();
}

#ifndef RELEASE
void CMeldDecalComponent::Render(const IEntity& entity, const IEntityComponent& component, SEntityPreviewContext& context) const
{
	if (context.bSelected)
	{
		const ColorB color = context.debugDrawInfo.color;
		const ColorB areaColor = ColorB(255, 160, 0);

		const Matrix34 volumeTransform = m_pEntity->GetSlotWorldTM(GetEntitySlotId());

		IRenderAuxGeom* pAuxRenderer = gEnv->pAuxGeomRenderer;

		// The box in which the models are melded, and its inner part where the effect has its full strength
		const float inner = 1.0f - clamp_tpl(m_border.value, 0.01f, 1.0f);
		pAuxRenderer->DrawAABB(AABB(Vec3(-1, -1, -1), Vec3(1, 1, 1)), volumeTransform, false, color, eBBD_Faceted);
		pAuxRenderer->DrawAABB(AABB(Vec3(-inner, -inner, -inner), Vec3(inner, inner, inner)), volumeTransform, false, areaColor, eBBD_Faceted);

		// Normal of the decal: the model whose surfaces face it more gets the bigger share
		const Vec3 center = volumeTransform.GetTranslation();
		pAuxRenderer->DrawLine(center, areaColor, center + volumeTransform.GetColumn2(), areaColor, 3.0f);
	}
}
#endif
}
}
