
#include "Precomp.h"
#include "VisibleBrush.h"
#include "VisibleFrame.h"
#include "RenderSubsystem.h"
#include "RenderDevice/RenderDevice.h"
#include "VM/ScriptCall.h"
#include "Engine.h"
#include "Packages/Engine/Actors/Brush/UMover.h"
#include "Packages/Engine/Actors/Info/ULevelInfo.h"
#include "Packages/Engine/Resources/Level/UModel.h"
#include "Packages/Engine/Resources/Level/UPolys.h"
#include "Math/hsb.h"

bool VisibleBrush::Draw(VisibleFrame* frame, UActor* actor, bool translucentPass)
{
	UMover* mover = UActor::TryCast<UMover>(actor);
	if (!mover)
		return false;

	engine->render->Stats.Actors++;

	UModel* brush = mover->Brush();
	const vec3& location = mover->Location();
	SceneNode brushframe = frame->Frame;

	engine->Level->Light.UpdateLightList(mover);

	brushframe.ObjectToWorld = mat4::translate(location) * Coords::Rotation(mover->Rotation()).ToMatrix() * mat4::scale(mover->MainScale().Scale) * mat4::translate(-mover->PrePivot());

	frame->Device->SetSceneNode(&brushframe);
	bool needTranslucentPass = false;

	for (const Poly& poly : brush->Polys->Polys)
	{
		if (DrawBrushPoly(frame, brush, poly, 0, mover, brushframe.ObjectToWorld, translucentPass))
			needTranslucentPass = true;
	}

	for (const Poly& poly : brush->Polys->Polys)
	{
		if (DrawBrushPoly(frame, brush, poly, 1, mover, brushframe.ObjectToWorld, translucentPass))
			needTranslucentPass = true;
	}

	frame->Device->SetSceneNode(&frame->Frame);
	return needTranslucentPass;
}

bool VisibleBrush::DrawBrushPoly(VisibleFrame* frame, UModel* model, const Poly& poly, int pass, UMover* mover, const mat4& objectToWorld, bool translucentPass)
{
	uint32_t PolyFlags = poly.PolyFlags;

	if (!engine->getEditorMode() && PolyFlags & PolyFlags::PF_Invisible)
		return false;

	bool isTranslucent = (PolyFlags & (PF_Translucent | PF_Modulated | PF_Highlighted)) != 0;
	if (isTranslucent && !translucentPass)
		return true;
	else if (!isTranslucent && translucentPass)
		return false;

	//UpdateTexture(poly.Texture);

	auto zoneActor = mover->Region().Zone;
	if (!zoneActor)
		zoneActor = engine->LevelInfo;
	float ZoneUPanSpeed = zoneActor->TexUPanSpeed();
	float ZoneVPanSpeed = zoneActor->TexVPanSpeed();

	SurfaceInfo surfaceinfo;
	UTexture* polyTex = poly.Texture;
	if (!polyTex)
		polyTex = engine->LevelInfo->DefaultTexture();

	TextureInfo texture;
	TextureInfo detailtex;
	TextureInfo macrotex;

	if (polyTex)
	{
		UTexture* tex = polyTex->GetAnimTexture();
		engine->render->UpdateTexture(tex);
		engine->render->UpdateTextureInfo(texture, poly, tex, ZoneUPanSpeed, ZoneVPanSpeed);
		surfaceinfo.Texture = &texture;

		if (polyTex->DetailTexture())
		{
			UTexture* tex = polyTex->DetailTexture()->GetAnimTexture();
			engine->render->UpdateTexture(tex);
			engine->render->UpdateTextureInfo(detailtex, poly, tex, ZoneUPanSpeed, ZoneVPanSpeed);
			surfaceinfo.DetailTexture = &detailtex;
		}

		if (polyTex->MacroTexture())
		{
			UTexture* tex = poly.Texture->MacroTexture()->GetAnimTexture();
			engine->render->UpdateTexture(tex);
			engine->render->UpdateTextureInfo(macrotex, poly, tex, ZoneUPanSpeed, ZoneVPanSpeed);
			surfaceinfo.MacroTexture = &macrotex;
		}
	}

	int numverts = (int)poly.Vertices.size();
	const vec3* points = poly.Vertices.data();

	SurfaceFacet facet;
	facet.MapCoords.Origin = poly.Base;
	facet.MapCoords.XAxis = poly.TextureU;
	facet.MapCoords.YAxis = poly.TextureV;
	facet.Vertices = const_cast<vec3*>(points);
	facet.VertexCount = numverts;

	TextureInfo lightmap;
	if ((PolyFlags & PF_Unlit) == 0)
		lightmap = engine->Level->Light.GetMoverLightmap(mover, poly, zoneActor, model);
	TextureInfo fogmap = engine->Level->Light.GetMoverFogmap(mover, poly, engine->CameraActor->Region().Zone, model);

	surfaceinfo.PolyFlags = PolyFlags;
	surfaceinfo.LightMap = lightmap.NumMips != 0 ? &lightmap : nullptr;
	surfaceinfo.FogMap = fogmap.NumMips != 0 ? &fogmap : nullptr;

	// Doors, lifts and switches are movers, and this is the only draw path they take. Without the
	// zone ambient and their own light list they were shaded from an uninitialised Ambient (garbage,
	// which is why they came out blue or black) while the room around them was lit normally.
	surfaceinfo.Ambient = hsbtorgb(zoneActor->AmbientHue(), zoneActor->AmbientSaturation(), zoneActor->AmbientBrightness());

	if (frame->Device->PackDynamicLighting && numverts > 0)
	{
		vec3 center(0.0f);
		for (int j = 0; j < numverts; j++)
			center += (objectToWorld * vec4(points[j], 1.0f)).xyz();
		center *= 1.0f / numverts;

		float surfaceRadius = 1.0f;
		for (int j = 0; j < numverts; j++)
			surfaceRadius = std::max(surfaceRadius, length((objectToWorld * vec4(points[j], 1.0f)).xyz() - center));

		LightSystem::SurfaceLightSample samples[SurfaceInfo::MaxSurfaceLights];
		bool specialLit = (PolyFlags & PF_SpecialLit) != 0;
		int numLights = engine->Level->Light.CollectSurfaceLights(center, surfaceRadius, samples, SurfaceInfo::MaxSurfaceLights, specialLit);
		// A mover with no lights draws black, and movers are the one thing a level cannot do
		// without. Two reasons a poly can come back empty: it is flagged special lit while the
		// room's lights are not, or the brush is larger than the light's reach so no light passes
		// the bounds test. Both have a sane answer - fall back rather than draw a black door.
		if (numLights == 0 && specialLit)
			numLights = engine->Level->Light.CollectSurfaceLights(center, surfaceRadius, samples, SurfaceInfo::MaxSurfaceLights, false);
		if (numLights == 0)
			numLights = engine->Level->Light.CollectSurfaceLights(center, 1.0f, samples, SurfaceInfo::MaxSurfaceLights, false);

		static int moverPolyCount = 0;
		static int moverDarkCount = 0;
		moverPolyCount++;
		if (numLights == 0)
			moverDarkCount++;
		if ((moverPolyCount % 240) == 0)
			LogMessage("Mover polys: " + std::to_string(moverPolyCount) + " drawn, " +
				std::to_string(moverDarkCount) + " with no lights");

		surfaceinfo.NumLights = numLights;
		for (int j = 0; j < numLights; j++)
		{
			surfaceinfo.LightLocations[j] = samples[j].Location;
			surfaceinfo.LightColors[j] = samples[j].Color;
			surfaceinfo.LightInvRadiusSquared[j] = samples[j].InvRadiusSquared;
		}
	}

	frame->Device->DrawComplexSurface(surfaceinfo, facet);
	return false;
}
