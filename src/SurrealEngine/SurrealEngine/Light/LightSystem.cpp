
#include "Precomp.h"
#include "LightSystem.h"
#include "Packages/Engine/Actors/UActor.h"
#include "Packages/Engine/Actors/Info/ULevelInfo.h"
#include "Packages/Engine/Resources/Level/ULevel.h"
#include "Packages/Engine/Resources/Level/UModel.h"
#include "Math/floating.h"
#include "Math/coords.h"
#include "Utils/Random.h"
#include "Engine.h"
#include "Render/RenderSubsystem.h"
#include "Math/hsb.h"
#include <chrono>

LightSystem::LightSystem()
{
}

LightSystem::~LightSystem()
{
}

void LightSystem::Tick(float levelTimeElapsed)
{
	AmbientGlowTime = std::fmod(AmbientGlowTime + 0.8f * levelTimeElapsed, 1.0f);
	AmbientGlowAmount = 0.30f + 0.20f * std::sin(radians(AmbientGlowTime * 360.0f));
}

void LightSystem::OnMapLoaded()
{
	// The level's geometry and lights are final by now, which is the only moment the volume can
	// be baked: after this every frame would have to rebuild it, and rebuilding it per frame is
	// exactly what made the screen space attempt crawl.
	BuildIrradianceGrid();

	engine->Level->Light.FogBalls.clear();
	engine->Level->Light.lmtextures.clear();
	engine->Level->Light.fogtextures.clear();

	std::set<UActor*> lightset;
	for (UActor* light : engine->Level->Model->Lights)
	{
		if (light)
			lightset.insert(light);
	}

	for (UActor* light : lightset)
	{
		if (light->VolumeRadius() != 0)
			engine->Level->Light.FogBalls.push_back(light);
	}
}

void LightSystem::BeginFrame()
{
	FrameCounter++;

	LightTree.Lights.clear();
	for (UActor* actor : engine->Level->Actors)
	{
		if (!actor)
			continue;

		uint8_t lightType = actor->LightType();
		if (lightType == LT_None || actor->LightBrightness() == 0)
			continue;

		bool needsUpdate = false;

		if (lightType > LT_Steady && lightType != LT_BackdropLight)
		{
			// Always invalidate lights that pulse and blink
			needsUpdate = true;
		}

		// Flicker lights flickered randomly every frame in UE1 but this looks terrible at higher refresh rates.
		// Use an upper cap on how often it will flicker that roughly matches what was probably intended.
		if (lightType == LT_Flicker && actor->Light.NextFlickerTime < actor->Level()->TimeSeconds())
		{
			constexpr float flickerFrameRate = 25.0f;
			actor->Light.NextFlickerTime = actor->Level()->TimeSeconds() + 1.0f / flickerFrameRate;
			actor->Light.FlickerRandom = (RandInt(1) != 0);
		}

		// Some light effects animate
		uint8_t lightEffect = actor->LightEffect();
		switch (lightEffect)
		{
		default:
		case LE_None:
		case LE_Warp:
		case LE_CloudCast:
		case LE_Unused:
		case LE_OmniBumpMap:
		case LE_Cylinder:
		case LE_NonIncidence:
		case LE_StaticSpot:
		case LE_Spotlight:
		case LE_Shell:
			// These don't animate
			break;

		case LE_Searchlight:
			// This one only updates if it has a light period
			if (actor->LightPeriod() != 0)
				needsUpdate = true;
			break;

		case LE_TorchWaver:
		case LE_FireWaver:
		case LE_WateryShimmer:
		case LE_SlowWave:
		case LE_FastWave:
		case LE_Shock:
		case LE_Disco:
		case LE_Interference:
		case LE_Rotor:
			needsUpdate = true;
			break;
		}

		if (needsUpdate)
			actor->Light.LastUpdate = FrameCounter;

		LightTree.Lights.push_back(actor);
	}
	LightTree.CreateTLAS();
}

void LightSystem::UpdateLightList(UActor* actor)
{
	vec3 location = actor->Location();

	if (!actor->TouchingLights.NeedsUpdate && actor->TouchingLights.Location == location)
		return;

	actor->TouchingLights.NeedsUpdate = false;
	actor->TouchingLights.Location = location;
	actor->TouchingLights.List.clear();

	if (actor->bUnlit())
		return;

	vec3 extents = actor->BspInfo.BoundingBox.extents();

	vec3 toplocation = location;
	vec3 bottomlocation = location;
	toplocation.z += extents.z * 0.5f;
	bottomlocation.z -= extents.z * 0.5f;

	LightTree.CollectLights(location, std::max(extents.x, std::max(extents.y, extents.z)));
	for (UActor* light : LightTree.CollectedLights)
	{
		if (!light->bCorona() && light->bSpecialLit() == actor->bSpecialLit())
		{
			float radius = light->WorldLightRadius();
			vec3 L = light->Location() - location;
			if (dot(L, L) < radius * radius && (
				!engine->Level->Collision.TraceAnyHit(light->Location(), toplocation, actor, false, true, true) ||
				!engine->Level->Collision.TraceAnyHit(light->Location(), location, actor, false, true, true) ||
				!engine->Level->Collision.TraceAnyHit(light->Location(), bottomlocation, actor, false, true, true)))
			{
				actor->TouchingLights.List.push_back(light);
			}
		}
	}
}

void LightSystem::SetLevel(ULevel* level)
{
	Level = level;
}

void LightSystem::BuildIrradianceGrid()
{
	using clock = std::chrono::steady_clock;
	const auto started = clock::now();

	Grid.Valid = false;
	Grid.Data.clear();
	Grid.Dims[0] = Grid.Dims[1] = Grid.Dims[2] = 0;

	if (!engine || !engine->Level || !engine->Level->Model || !engine->render || !engine->render->Device)
		return;

	// Drop the previous map's volume before anything else. If this map bakes nothing, sampling the
	// old one would light it with another level's rooms.
	engine->render->Device->SetIrradianceGrid(vec3(0.0f), vec3(0.0f), 0, 0, 0, nullptr);

	UModel* model = engine->Level->Model;
	if ((int)model->Bounds.size() == 0)
		return;

	// The level's own extents, so the volume covers the map rather than a guess.
	vec3 bmin(1e30f, 1e30f, 1e30f);
	vec3 bmax(-1e30f, -1e30f, -1e30f);
	for (int i = 0; i < (int)model->Bounds.size(); i++)
	{
		const BBox& box = model->Bounds[i];
		bmin = vec3(std::min(bmin.x, box.min.x), std::min(bmin.y, box.min.y), std::min(bmin.z, box.min.z));
		bmax = vec3(std::max(bmax.x, box.max.x), std::max(bmax.y, box.max.y), std::max(bmax.z, box.max.z));
	}
	if (!std::isfinite(bmin.x) || !std::isfinite(bmax.x) || !std::isfinite(bmin.y) ||
		!std::isfinite(bmax.y) || !std::isfinite(bmin.z) || !std::isfinite(bmax.z))
		return;

	// Static lights only. A light that moves or flickers was never in the level at load, and
	// baking it here would leave its light painted where it used to be.
	struct BakeLight
	{
		vec3 Location;
		vec3 Color;
		float Radius;
	};
	std::vector<BakeLight> lights;
	for (UActor* actor : engine->Level->Actors)
	{
		if (!actor)
			continue;
		uint8_t type = actor->LightType();
		if (type == LT_None || type > LT_Steady)
			continue;
		if (actor->bCorona() || actor->LightBrightness() == 0)
			continue;
		float radius = actor->WorldLightRadius();
		if (radius <= 1.0f)
			continue;
		BakeLight light;
		light.Location = actor->Location();
		light.Color = hsbtorgb(actor->LightHue(), actor->LightSaturation(), actor->LightBrightness());
		light.Radius = radius;
		lights.push_back(light);
		if (lights.size() >= 64)
			break;
	}

	vec3 margin(96.0f, 96.0f, 96.0f);
	bmin -= margin;
	bmax += margin;
	vec3 extent = bmax - bmin;

	// 160 units per cell: fine enough to separate a doorway from the room behind it, coarse
	// enough that the whole level is a few tens of thousands of cells rather than millions.
	const float cell = 160.0f;
	int dims[3];
	dims[0] = std::clamp((int)std::ceil(extent.x / cell), 4, 48);
	dims[1] = std::clamp((int)std::ceil(extent.y / cell), 4, 48);
	dims[2] = std::clamp((int)std::ceil(extent.z / cell), 4, 24);
	vec3 cellSize(extent.x / dims[0], extent.y / dims[1], extent.z / dims[2]);

	const int total = dims[0] * dims[1] * dims[2];
	std::vector<vec3> direct((size_t)total);
	std::vector<float> open((size_t)total, 1.0f);

	static const vec3 axes[6] = { vec3(1, 0, 0), vec3(-1, 0, 0), vec3(0, 1, 0), vec3(0, -1, 0), vec3(0, 0, 1), vec3(0, 0, -1) };

	for (int z = 0; z < dims[2]; z++)
	{
		for (int y = 0; y < dims[1]; y++)
		{
			for (int x = 0; x < dims[0]; x++)
			{
				const int index = x + dims[0] * (y + dims[1] * z);
				vec3 p(bmin.x + (x + 0.5f) * cellSize.x, bmin.y + (y + 0.5f) * cellSize.y, bmin.z + (z + 0.5f) * cellSize.z);

				// Light arriving here, with every light tested against the world geometry. That
				// trace is what makes a corner dark without anyone having to paint it.
				vec3 sum(0.0f, 0.0f, 0.0f);
				for (size_t l = 0; l < lights.size(); l++)
				{
					const BakeLight& light = lights[l];
					vec3 delta = p - light.Location;
					float distSqr = dot(delta, delta);
					if (distSqr > light.Radius * light.Radius)
						continue;
					// Start the trace a little way out of the light. A level light usually sits flush
					// with the surface it is lighting, and a ray starting inside that surface is
					// blocked by it at once, which would report every light as hidden from everything.
					float length = std::sqrt(distSqr);
					vec3 from = light.Location + (length > 1.0f ? delta * (4.0f / length) : vec3(0.0f));
					if (engine->Level->Collision.TraceAnyHit(from, p, nullptr, false, true, true))
						continue;
					sum += light.Color * VertexLight::LightDistanceFalloff(distSqr / (light.Radius * light.Radius));
				}
				direct[index] = sum;

				// How enclosed this point is: six axis probes out to a little over a cell. A
				// point in the middle of a room sees all six, a point in a corner sees few.
				// Probes shorter than a cell. At 1.5 cells every probe in a corridor hit a wall or
				// the floor and the whole level read as fully enclosed, which is a uniform dim, not
				// occlusion.
				float probeLength = std::min(cellSize.x, std::min(cellSize.y, cellSize.z)) * 0.45f;
				int blocked = 0;
				for (int a = 0; a < 6; a++)
				{
					vec3 probe = p + axes[a] * probeLength;
					if (engine->Level->Collision.TraceAnyHit(p, probe, nullptr, false, true, true))
						blocked++;
				}
				open[index] = 1.0f - blocked / 6.0f;
			}
		}
	}

	// One bounce, as a blur of the direct field. Light that lands on a wall leaves it in every
	// direction, so the cell behind the wall's lit side is the one that receives it.
	std::vector<vec3> bounce = direct;
	for (int pass = 0; pass < 2; pass++)
	{
		std::vector<vec3> next = bounce;
		for (int z = 0; z < dims[2]; z++)
		{
			for (int y = 0; y < dims[1]; y++)
			{
				for (int x = 0; x < dims[0]; x++)
				{
					const int index = x + dims[0] * (y + dims[1] * z);
					vec3 sum = bounce[index];
					int count = 1;
					if (x > 0) { sum += bounce[index - 1]; count++; }
					if (x + 1 < dims[0]) { sum += bounce[index + 1]; count++; }
					if (y > 0) { sum += bounce[index - dims[0]]; count++; }
					if (y + 1 < dims[1]) { sum += bounce[index + dims[0]]; count++; }
					if (z > 0) { sum += bounce[index - dims[0] * dims[1]]; count++; }
					if (z + 1 < dims[2]) { sum += bounce[index + dims[0] * dims[1]]; count++; }
					next[index] = sum / (float)count;
				}
			}
		}
		bounce = next;
	}

	std::vector<uint8_t> data((size_t)total * 4);
	for (int i = 0; i < total; i++)
	{
		// A single bounce is dimmer than the light that produced it, and the buffer is 8 bit, so
		// the term is scaled up here and scaled back down by the composite strength.
		vec3 c = bounce[i] * 4.0f;
		data[i * 4 + 0] = (uint8_t)std::clamp((int)(c.r * 255.0f), 0, 255);
		data[i * 4 + 1] = (uint8_t)std::clamp((int)(c.g * 255.0f), 0, 255);
		data[i * 4 + 2] = (uint8_t)std::clamp((int)(c.b * 255.0f), 0, 255);
		data[i * 4 + 3] = (uint8_t)std::clamp((int)(open[i] * 255.0f), 0, 255);
	}

	// What the bake actually produced. "The light did nothing" and "there was no light" have to be
	// distinguishable from outside, because the volume is invisible either way.
	{
		int litCells = 0;
		float sumOpen = 0.0f;
		vec3 maxLit(0.0f);
		vec3 sumLit(0.0f);
		for (int i = 0; i < total; i++)
		{
			sumOpen += open[i];
			vec3 c = bounce[i];
			if (c.x + c.y + c.z > 0.004f)
			{
				litCells++;
				sumLit += c;
			}
			maxLit = vec3(std::max(maxLit.x, c.x), std::max(maxLit.y, c.y), std::max(maxLit.z, c.z));
		}
		char stats[256];
		snprintf(stats, sizeof(stats), "irradiance grid: %d of %d cells lit, mean %.4f %.4f %.4f, peak %.4f %.4f %.4f, open %.2f",
			litCells, total,
			litCells > 0 ? sumLit.x / litCells : 0.0f, litCells > 0 ? sumLit.y / litCells : 0.0f,
			litCells > 0 ? sumLit.z / litCells : 0.0f, maxLit.x, maxLit.y, maxLit.z,
			total > 0 ? sumOpen / total : 0.0f);
		LogMessage(stats);
	}

	Grid.Min = bmin;
	Grid.Extent = extent;
	Grid.Dims[0] = dims[0];
	Grid.Dims[1] = dims[1];
	Grid.Dims[2] = dims[2];
	Grid.Data = std::move(data);
	Grid.Valid = true;

	engine->render->Device->SetIrradianceGrid(Grid.Min, Grid.Extent, Grid.Dims[0], Grid.Dims[1], Grid.Dims[2], Grid.Data.data());

	long long elapsed = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - started).count();
	LogMessage("irradiance grid: " + std::to_string(dims[0]) + "x" + std::to_string(dims[1]) + "x" + std::to_string(dims[2]) +
		" cells, " + std::to_string((int)lights.size()) + " static lights, " + std::to_string(elapsed) + " ms");
}
