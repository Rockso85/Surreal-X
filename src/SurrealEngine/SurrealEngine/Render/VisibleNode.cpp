
#include "Precomp.h"
#include "VisibleNode.h"
#include "VisibleDecal.h"
#include "RenderSubsystem.h"
#include "Engine.h"
#include "Packages/Engine/Resources/Level/ULevel.h"
#include "Packages/Engine/Resources/Level/UModel.h"
#include "Packages/Engine/Actors/Info/UZoneInfo.h"
#include "Packages/Engine/Actors/Info/ULevelInfo.h"
#include "Math/hsb.h"

void VisibleNode::Draw(VisibleFrame* frame)
{
	UModel* model = engine->Level->Model;
	BspSurface& surface = model->Surfaces[Node->Surf];

	const vec3& UVec = model->Vectors[surface.vTextureU];
	const vec3& VVec = model->Vectors[surface.vTextureV];
	const vec3& Base = model->Points[surface.pBase];

	engine->render->UpdateTexture(surface.Material);

	auto zoneActor = engine->GetZoneActor(Front ? Node->Zone0 : Node->Zone1);

	// If no ZoneInfo is found, use the values from LevelInfo instead.
	float ZoneUPanSpeed = zoneActor->TexUPanSpeed();
	float ZoneVPanSpeed = zoneActor->TexVPanSpeed();

	// No material means the level's default texture, not a missing polygon: skipping these left
	// holes in the level where surfaces had no material.
	UTexture* tex;
	if (surface.Material)
		tex = surface.Material->GetAnimTexture();
	else
		tex = engine->LevelInfo->DefaultTexture();

	TextureInfo texture;
	engine->render->UpdateTexture(tex);
	engine->render->UpdateTextureInfo(texture, surface, tex, ZoneUPanSpeed, ZoneVPanSpeed);

	TextureInfo detailtex;
	if (surface.Material && surface.Material->DetailTexture())
	{
		tex = surface.Material->DetailTexture()->GetAnimTexture();
		engine->render->UpdateTexture(tex);
		engine->render->UpdateTextureInfo(detailtex, surface, tex, ZoneUPanSpeed, ZoneVPanSpeed);
	}

	TextureInfo macrotex;
	if (surface.Material && surface.Material->MacroTexture())
	{
		tex = surface.Material->MacroTexture()->GetAnimTexture();
		engine->render->UpdateTexture(tex);
		engine->render->UpdateTextureInfo(macrotex, surface, tex, ZoneUPanSpeed, ZoneVPanSpeed);
	}

	int numverts = Node->NumVertices;
	vec3* points = engine->render->GetTempVertexBuffer(numverts);

	BspVert* v = &model->Vertices[Node->VertPool];
	if (frame->MirrorFlag)
	{
		for (int j = 0; j < numverts; j++)
		{
			points[numverts - 1 - j] = model->Points[v[j].Vertex];
		}
	}
	else
	{
		for (int j = 0; j < numverts; j++)
		{
			points[j] = model->Points[v[j].Vertex];
		}
	}

	TextureInfo lightmap;
	if ((PolyFlags & PF_Unlit) == 0)
		lightmap = engine->Level->Light.GetLevelLightmap(surface, zoneActor, model);
	TextureInfo fogmap = engine->Level->Light.GetLevelFogmap(surface, engine->CameraActor->Region().Zone, model);

	SurfaceInfo surfaceinfo;
	surfaceinfo.PolyFlags = PolyFlags;
	surfaceinfo.Texture = &texture;
	surfaceinfo.MacroTexture = surface.Material && surface.Material->MacroTexture() ? &macrotex : nullptr;
	surfaceinfo.DetailTexture = surface.Material && surface.Material->DetailTexture() ? &detailtex : nullptr;
	surfaceinfo.LightMap = lightmap.NumMips != 0 ? &lightmap : nullptr;
	surfaceinfo.FogMap = fogmap.NumMips != 0 ? &fogmap : nullptr;

	// The zone's ambient term, which live lighting needs as its base. hsbtorgb is the same
	// conversion the lightmap bake uses, so a dynamically lit surface starts from the colour
	// the baked one would have had.
	surfaceinfo.Ambient = hsbtorgb(zoneActor->AmbientHue(), zoneActor->AmbientSaturation(), zoneActor->AmbientBrightness());

	// Lights that reach this surface: for the bump mapping in the renderer, and for live level
	// lighting where every lightmapped polygon needs its own list. The centre and radius come
	// from the polygon itself so the query only sees lights that can matter.
	if (frame->Device->PackDynamicLighting || (frame->Device->PackNormalMaps && tex && !tex->BumpMipmaps.empty()))
	{
		vec3 aabbMin = points[0];
		vec3 aabbMax = points[0];
		vec3 center(0.0f);
		for (int j = 0; j < numverts; j++)
		{
			center += points[j];
			aabbMin.x = std::min(aabbMin.x, points[j].x);
			aabbMin.y = std::min(aabbMin.y, points[j].y);
			aabbMin.z = std::min(aabbMin.z, points[j].z);
			aabbMax.x = std::max(aabbMax.x, points[j].x);
			aabbMax.y = std::max(aabbMax.y, points[j].y);
			aabbMax.z = std::max(aabbMax.z, points[j].z);
		}
		center *= 1.0f / numverts;
		float surfaceRadius = length(aabbMax - aabbMin) * 0.5f + 1.0f;

		LightSystem::SurfaceLightSample samples[SurfaceInfo::MaxSurfaceLights];
		int numLights = engine->Level->Light.CollectSurfaceLights(center, surfaceRadius, samples, SurfaceInfo::MaxSurfaceLights, (PolyFlags & PF_SpecialLit) != 0);
		surfaceinfo.NumLights = numLights;
		for (int j = 0; j < numLights; j++)
		{
			surfaceinfo.LightLocations[j] = samples[j].Location;
			surfaceinfo.LightColors[j] = samples[j].Color;
			surfaceinfo.LightInvRadiusSquared[j] = samples[j].InvRadiusSquared;
		}
	}

	SurfaceFacet facet;
	facet.MapCoords.Origin = Base;
	facet.MapCoords.XAxis = UVec;
	facet.MapCoords.YAxis = VVec;
	facet.Vertices = points;
	facet.VertexCount = numverts;

	frame->Device->DrawComplexSurface(surfaceinfo, facet);
	engine->render->Stats.Surfaces++;

	VisibleDecal decal;
	decal.DrawDecals(frame, Node);
}
