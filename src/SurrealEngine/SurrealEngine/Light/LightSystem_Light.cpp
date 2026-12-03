
#include "Precomp.h"
#include "LightSystem.h"
#include "RenderDevice/RenderDevice.h"
#include "Engine.h"
#include "Render/RenderSubsystem.h"
#include "Math/hsb.h"
#include "Packages/Engine/Actors/Brush/UMover.h"
#include "Packages/Engine/Actors/Info/UZoneInfo.h"
#include "Packages/Engine/Resources/Level/UPolys.h"
#include "Packages/Engine/Resources/Level/UModel.h"

TextureInfo LightSystem::GetMoverLightmap(UMover* mover, const Poly& poly, UZoneInfo* zoneActor, UModel* model)
{
	Coords localCoords;
	localCoords.Origin = -poly.Base;
	localCoords.XAxis = poly.TextureU;
	localCoords.YAxis = poly.TextureV;
	localCoords.ZAxis = poly.Normal;

	vec3 scale = mover->MainScale().Scale;

	mat4 objectToWorld;
	if (mover->bDynamicLightMover())
	{
		vec3 moverLocation = mover->Location();
		Rotator moverRotation = mover->Rotation();
		objectToWorld = mat4::translate(moverLocation) * Coords::Rotation(moverRotation).ToMatrix() * mat4::scale(scale) * mat4::translate(-mover->PrePivot()) * localCoords.ToMatrix();
	}
	else
	{
		vec3 moverLocation = mover->BasePos() + mover->KeyPos()[mover->BrushRaytraceKey()];
		Rotator moverRotation = mover->BaseRot() + mover->KeyRot()[mover->BrushRaytraceKey()];
		objectToWorld = mat4::translate(moverLocation) * Coords::Rotation(moverRotation).ToMatrix() * mat4::scale(scale) * mat4::translate(-mover->PrePivot()) * localCoords.ToMatrix();
	}
	Coords worldCoords = Coords::FromMatrix(objectToWorld);

	if (!mover->Light.Calculated)
	{
		vec3 location = { 0.0f };
		float radius = 0.0f;
		if (!poly.Vertices.empty())
		{
			vec3 aabbMin = poly.Vertices.front();
			vec3 aabbMax = aabbMin;
			for (const vec3& v : poly.Vertices)
			{
				aabbMin.x = std::min(aabbMin.x, v.x);
				aabbMin.y = std::min(aabbMin.y, v.y);
				aabbMin.z = std::min(aabbMin.z, v.z);
				aabbMax.x = std::max(aabbMax.x, v.x);
				aabbMax.y = std::max(aabbMax.y, v.y);
				aabbMax.z = std::max(aabbMax.z, v.z);
			}
			auto halfmin = aabbMin * 0.5f;
			auto halfmax = aabbMax * 0.5f;
			location = halfmax + halfmin;
			radius = length(halfmax - halfmin);
		}
		mover->Light.Calculated = true;
		mover->Light.Center = location;
		mover->Light.Radius = radius;
	}

	// There is probably a better way to calculate this
	vec3 worldLocation = (objectToWorld * vec4(mover->Light.Center, 1.0f)).xyz();
	vec3 v = (objectToWorld * vec4(mover->Light.Center + vec3(mover->Light.Radius), 1.0f)).xyz() - worldLocation;
	float worldRadius = length(v);

	return GetLightmap(
		model, poly.BrushPolyIndex, worldCoords, zoneActor,
		worldLocation,
		worldRadius,
		mover->bDynamicLightMover() ? mover : nullptr, mover->bSpecialLit());
}

TextureInfo LightSystem::GetLevelLightmap(BspSurface& surface, UZoneInfo* zoneActor, UModel* model)
{
	Coords mapCoords;
	mapCoords.Origin = model->Points[surface.pBase];
	mapCoords.XAxis = model->Vectors[surface.vTextureU];
	mapCoords.YAxis = model->Vectors[surface.vTextureV];
	mapCoords.ZAxis = model->Vectors[surface.vNormal];
	return GetLightmap(model, surface.LightMap, mapCoords, zoneActor, surface.Center, surface.Radius, nullptr, surface.PolyFlags & PF_SpecialLit);
}

TextureInfo LightSystem::GetLightmap(UModel* model, int lightmapIndex, const Coords& coords, UZoneInfo* zoneActor, const vec3& worldLocation, float radius, UMover* dynamicMover, bool specialLit)
{
	if (lightmapIndex < 0)
		return {};

	LightMapIndex& lmindex = model->LightMap[lightmapIndex];

	uint32_t ambientID = (((uint32_t)zoneActor->AmbientHue()) << 16) | (((uint32_t)zoneActor->AmbientSaturation()) << 8) | (uint32_t)zoneActor->AmbientBrightness();
	uint64_t cacheID = (((uint64_t)lmindex.LMCacheID) << 32) | (((uint64_t)ambientID) << 8) | 1;

	if (dynamicMover)
	{
		// Place mover ID in upper 12 bits (4096 movers). This leaves 20 bits (1 million) for the lightmaps.
		if (dynamicMover->Light.MoverID == 0)
			dynamicMover->Light.MoverID = NextMoverID++;
		cacheID |= ((uint64_t)dynamicMover->Light.MoverID) << 52;
	}

	int checkCounter = LightmapCheckCounter++;

	// Collect lights for the lightmap and check if they changed

	int lastStaticUpdate = -100;
	int lastDynamicUpdate = -100;
	TempDynLightList.clear();

	if (!dynamicMover)
	{
		// Examine all the lights that are statically baked into the map:

		if (lmindex.LightActors >= 0)
		{
			UActor** lightlist = &model->Lights[lmindex.LightActors];
			for (int lightindex = 0; lightlist[lightindex] != nullptr; lightindex++)
			{
				UActor* light = lightlist[lightindex];
				CheckLight(light);
				lastStaticUpdate = std::max(lastStaticUpdate, light->Light.LastUpdate);

				// Mark the light as visited so the second pass doesn't pick it up
				light->Light.LightmapCheckCounter = checkCounter;
			}
		}

		// Look at all lights potentially touching the surface. They go into our dynamic light list:

		LightTree.CollectLights(worldLocation, radius);
		for (UActor* light : LightTree.CollectedLights)
		{
			if (light->Light.LightmapCheckCounter != checkCounter)
			{
				light->Light.LightmapCheckCounter = checkCounter;
				if (!light->bStatic() && !light->bNoDelete() && light->bSpecialLit() == specialLit)
				{
					CheckLight(light);
					lastDynamicUpdate = std::max(lastDynamicUpdate, light->Light.LastUpdate);
					TempDynLightList.push_back(light);
				}
			}
		}
	}
	else
	{
		// To do: ideally we only want to do this if the mover moved
		lastDynamicUpdate = FrameCounter;

		for (UActor* light : dynamicMover->TouchingLights.List)
		{
			CheckLight(light);
			lastDynamicUpdate = std::max(lastDynamicUpdate, light->Light.LastUpdate);
			TempDynLightList.push_back(light);
		}
	}

	// If anything changed update the lightmap:

	bool bRealtimeChanged = false;
	auto& lmtexture = lmtextures[cacheID];
	if (!lmtexture || lmtexture->LastStaticUpdate != lastStaticUpdate || lmtexture->LastDynamicUpdate != lastDynamicUpdate)
	{
		engine->render->Stats.LightmapsUpdated++;

		Builder.Setup(model, coords, lightmapIndex);

		if (!lmtexture || lmtexture->Mip.Width != Builder.Width() || lmtexture->Mip.Height != Builder.Height())
		{
			lmtexture = std::make_unique<LightmapTexture>();
			lmtexture->Format = TextureFormat::RGBA32_F;
			lmtexture->Mip.Width = Builder.Width();
			lmtexture->Mip.Height = Builder.Height();
			lmtexture->Mip.Data.resize((size_t)lmtexture->Mip.Width * lmtexture->Mip.Height * sizeof(vec4));
		}

		if (dynamicMover)
		{
			Builder.SetAmbientLight(zoneActor);
		}
		else if (lmtexture->LastStaticUpdate != lastStaticUpdate)
		{
			Builder.SetAmbientLight(zoneActor);
			Builder.AddStaticLights(model, lightmapIndex);
			Builder.SaveStaticLight(lmtexture->StaticLightColors);
		}
		else if (lmtexture->StaticLightColors.size() == Builder.Width() * Builder.Height())
		{
			Builder.LoadStaticLight(lmtexture->StaticLightColors);
		}

		Builder.AddDynamicLights(model, lightmapIndex, TempDynLightList);

		UnrealMipmap& lmmip = lmtexture->Mip;
		vec4* dest = (vec4*)lmmip.Data.data();
		const vec3* src = Builder.Pixels();
		int count = lmmip.Width * lmmip.Height;
		for (int i = 0; i < count; i++)
		{
			dest[i].r = std::min(src[i].r, 1.0f);
			dest[i].g = std::min(src[i].g, 1.0f);
			dest[i].b = std::min(src[i].b, 1.0f);
			dest[i].a = 1.0f;
		}

		lmtexture->LastStaticUpdate = lastStaticUpdate;
		lmtexture->LastDynamicUpdate = lastDynamicUpdate;
		bRealtimeChanged = true;
	}

	TextureInfo texinfo;
	texinfo.bRealtimeChanged = bRealtimeChanged;
	texinfo.CacheID = cacheID;
	texinfo.Format = lmtexture->Format;
	texinfo.Mips = &lmtexture->Mip;
	texinfo.NumMips = 1;
	texinfo.USize = texinfo.Mips[0].Width;
	texinfo.VSize = texinfo.Mips[0].Height;
	texinfo.Pan = { lmindex.PanX, lmindex.PanY };
	texinfo.UScale = lmindex.UScale;
	texinfo.VScale = lmindex.VScale;
	return texinfo;
}

void LightSystem::CheckLight(UActor* light)
{
	if (light->Light.LastCheck == FrameCounter)
		return;

	light->Light.LastCheck = FrameCounter;

	vec3 location = light->Location();
	float radius = light->WorldLightRadius();
	uint8_t type = light->LightType();
	uint8_t effect = light->LightEffect();
	uint8_t hue = light->LightHue();
	uint8_t saturation = light->LightSaturation();
	uint8_t brightness = light->LightBrightness();
	if (
		location != light->Light.Location ||
		radius != light->Light.Radius ||
		type != light->Light.Type ||
		effect != light->Light.Effect ||
		hue != light->Light.Hue ||
		saturation != light->Light.Saturation ||
		brightness != light->Light.Brightness)
	{
		light->Light.Location = location;
		light->Light.Radius = radius;
		light->Light.Type = type;
		light->Light.Effect = effect;
		light->Light.Hue = hue;
		light->Light.Saturation = saturation;
		light->Light.Brightness = brightness;
		light->Light.LastUpdate = FrameCounter;
	}
}

static float LightDistanceFalloff(float distsqr)
{
	float v = std::sqrt(distsqr + 0.0001f);
	float v2 = v * v;
	float v3 = v2 * v;
	return std::min((1.0f + 2.0f * v3 - 3.0f * v2) / v, 1.0f);
}

static bool IsFogballBetweenCameraAndMesh(vec3 cameraPos, vec3 meshCenter, float meshRadius, vec3 fogballCenter, float fogballRadius)
{
	float r = fogballRadius + meshRadius;
	vec3 l = fogballCenter - cameraPos;
	float l2 = dot(l, l);
	float r2 = r * r;
	if (l2 <= r2)
		return true; // Camera is inside the fogball

	vec3 d = meshCenter - cameraPos;
	float rayLength = std::sqrt(dot(d, d));
	if (rayLength <= FLT_EPSILON)
		return false;
	d /= rayLength;
	float s = dot(l, d);
	if (s < 0.0f)
		return false; // Fogball is behind

	float s2 = s * s;
	float m2 = l2 - s2;
	if (m2 > r2)
		return false; // Ray from camera to mesh never hits the fogball

	// We have a hit. Is it between mesh and camera?
	float q = std::sqrt(r2 - m2);
	float t = l2 > r2 ? s - q : s + q;
	return t >= 0.0f && t <= rayLength;
}


int LightSystem::CollectSurfaceLights(const vec3& center, float radius, SurfaceLightSample* lights, int maxLights, bool specialLit)
{
	LightTree.CollectLights(center, radius);

	int count = 0;
	float weakest = 0.0f;

	for (UActor* light : LightTree.CollectedLights)
	{
		if (!light || light->bCorona() || light->LightType() == LT_None)
			continue;
		if (light->bSpecialLit() != specialLit)
			continue;

		float lightRadius = light->WorldLightRadius();
		if (lightRadius <= 0.0f)
			continue;

		// A polygon is lit by any light whose sphere reaches any part of it, not only by lights
		// that reach its centre. Level polygons are often tens of metres across, so testing the
		// centre alone left whole floors and walls with an empty light list - they fell back to
		// the zone's ambient and the room rendered almost black.
		vec3 L = light->Location() - center;
		float distance = length(L) - radius;
		if (distance < 0.0f)
			distance = 0.0f;
		float distsqr = (distance * distance) / (lightRadius * lightRadius);
		if (distsqr >= 1.0f)
			continue;

		vec3 color = LightmapBuilder::GetLightColor(light);
		float attenuation = VertexLight::LightDistanceFalloff(distsqr);
		float weight = (color.r + color.g + color.b) * attenuation;
		if (weight <= 0.0f)
			continue;

		SurfaceLightSample sample;
		sample.Location = light->Location();
		sample.Color = color;
		float invRadius = 1.0f / lightRadius;
		sample.InvRadiusSquared = invRadius * invRadius;

		if (count < maxLights)
		{
			lights[count++] = sample;
			weakest = weight;
			for (int i = 0; i < count; i++)
			{
				vec3 c = lights[i].Color;
				float attenuationAtCenter = VertexLight::LightDistanceFalloff(dot(lights[i].Location - center, lights[i].Location - center) * lights[i].InvRadiusSquared);
				float w = (c.r + c.g + c.b) * attenuationAtCenter;
				if (i == 0 || w < weakest)
					weakest = w;
			}
		}
		else if (weight > weakest)
		{
			// Keep the strongest lights: eight is what the shader has room for.
			int weakestIndex = 0;
			float weakestWeight = -1.0f;
			for (int i = 0; i < count; i++)
			{
				vec3 c = lights[i].Color;
				float attenuationAtCenter = VertexLight::LightDistanceFalloff(dot(lights[i].Location - center, lights[i].Location - center) * lights[i].InvRadiusSquared);
				float w = (c.r + c.g + c.b) * attenuationAtCenter;
				if (weakestWeight < 0.0f || w < weakestWeight)
				{
					weakestWeight = w;
					weakestIndex = i;
				}
			}
			if (weight > weakestWeight)
			{
				lights[weakestIndex] = sample;
				weakest = weight;
			}
		}
	}

	return count;
}

void LightSystem::InitVertexLight(VertexLight& out, UActor* actor, UZoneInfo* zoneActor, const vec4& boundingSphere)
{
	// AmbientGlow value 255 is a special pulsating effect used for powerups
	float ambientGlow = actor->AmbientGlow() == 255 ? AmbientGlowAmount : actor->AmbientGlow() * (1.0f / 255.0f);
	out.AmbientColor = ambientGlow + hsbtorgb(zoneActor->AmbientHue(), zoneActor->AmbientSaturation(), zoneActor->AmbientBrightness());
	out.ScaleGlow = actor->ScaleGlow() * 1.5f;

	// TouchingLights is filled by the engine's touch notifications, which this port does not run
	// for every actor, so most meshes ended up with no lights at all: they drew with the zone's
	// ambient only, which is black in a dark zone and blue wherever the zone's ambient is blue.
	// Query the light tree around the actor's bounding sphere instead, the same way surfaces do.
	vec3 sphereCenter(boundingSphere.x, boundingSphere.y, boundingSphere.z);
	float sphereRadius = boundingSphere.w > 0.0f ? boundingSphere.w : 16.0f;

	// Strongest lights first, the way surfaces pick theirs. Taking the light tree's order as it
	// comes put whatever the tree returned into the eight slots - often distant lamps whose colour
	// had nothing to do with the room - and special lights (blue in most maps) were lighting meshes
	// that are not special lit at all, which is what tinted interactive objects blue.
	struct Candidate
	{
		UActor* Light;
		float Weight;
	};
	Candidate candidates[64];
	int candidateCount = 0;

	LightTree.CollectLights(sphereCenter, sphereRadius);
	for (UActor* light : LightTree.CollectedLights)
	{
		if (!light || light->LightType() == LT_None || light->bCorona() || light->LightBrightness() == 0)
			continue;
		if (light->bSpecialLit() != actor->bSpecialLit())
			continue;

		float lightRadius = light->WorldLightRadius();
		if (lightRadius <= 0.0f)
			continue;

		// Reaches any part of the mesh, not just its centre.
		vec3 L = light->Location() - sphereCenter;
		float distance = length(L) - sphereRadius;
		if (distance < 0.0f)
			distance = 0.0f;
		float distsqr = (distance * distance) / (lightRadius * lightRadius);
		if (distsqr >= 1.0f)
			continue;

		vec3 color = LightmapBuilder::GetLightColor(light);
		float weight = (color.r + color.g + color.b) * VertexLight::LightDistanceFalloff(distsqr);
		if (weight <= 0.0f || candidateCount >= 64)
			continue;

		candidates[candidateCount].Light = light;
		candidates[candidateCount].Weight = weight;
		candidateCount++;
	}

	std::sort(candidates, candidates + candidateCount, [](const Candidate& a, const Candidate& b)
	{
		return a.Weight > b.Weight;
	});

	int lightIndex = 0;
	for (int i = 0; i < candidateCount && lightIndex < VertexLight::MaxLights; i++)
	{
		UActor* light = candidates[i].Light;
		float lightRadius = light->WorldLightRadius();
		out.Lights[lightIndex].Location = light->Location();
		out.Lights[lightIndex].Color = LightmapBuilder::GetLightColor(light);
		float invRadius = 1.0f / lightRadius;
		out.Lights[lightIndex].InvRadiusSquared = invRadius * invRadius;
		lightIndex++;
	}
	out.NumLights = lightIndex;

	// Actor lighting is the one path that has three ways to end up lit by ambient alone, and they
	// need different fixes: no lights found near the mesh, ScaleGlow zero (it multiplies the whole
	// light term), or the per-pixel path not taken at all. Say which, once per 240 meshes.
	static int actorLightCalls = 0;
	static int actorLightEmpty = 0;
	static int actorLightScaleGlowZero = 0;
	actorLightCalls++;
	if (lightIndex == 0)
		actorLightEmpty++;
	if (out.ScaleGlow <= 0.0f)
		actorLightScaleGlowZero++;
	if ((actorLightCalls % 240) == 0)
		LogMessage("Actor lights: " + std::to_string(actorLightCalls) + " meshes, " +
			std::to_string(actorLightEmpty) + " with no lights found, " +
			std::to_string(actorLightScaleGlowZero) + " with ScaleGlow 0, last ambient " +
			std::to_string(out.AmbientColor.r) + "/" + std::to_string(out.AmbientColor.g) + "/" +
			std::to_string(out.AmbientColor.b) + " glow " + std::to_string(out.ScaleGlow) +
			" lights " + std::to_string(out.NumLights));

	out.CameraLocation = engine->CameraLocation;

	int fogIndex = 0;
	for (UActor* light : FogBalls)
	{
		if (light->FogInfo.brightness < 0.0f)
		{
			light->FogInfo.fogcolor = hsbtorgb(light->LightHue(), light->LightSaturation(), 128);
			light->FogInfo.brightness = light->LightBrightness() * (1.0f / 255.0f) * light->VolumeBrightness() * (1.0f / 64.0f);
			light->FogInfo.fog = light->VolumeFog() * (1.0f / 255.0f);
			light->FogInfo.radius = light->WorldVolumetricRadius();
			light->FogInfo.location = light->Location();
		}

		if (light->FogInfo.brightness <= 0.0f || !IsFogballBetweenCameraAndMesh(out.CameraLocation, boundingSphere.xyz(), boundingSphere.w, light->FogInfo.location, light->FogInfo.radius))
			continue;

		out.FogBalls[fogIndex].fogcolor = light->FogInfo.fogcolor;
		out.FogBalls[fogIndex].brightness = light->FogInfo.brightness;
		out.FogBalls[fogIndex].fog = light->FogInfo.fog;
		out.FogBalls[fogIndex].radius = light->FogInfo.radius;
		out.FogBalls[fogIndex].lightpos = light->FogInfo.location;

		fogIndex++;
		if (fogIndex == VertexLight::MaxFogBalls)
			break;
	}
	out.NumFogBalls = fogIndex;
}
