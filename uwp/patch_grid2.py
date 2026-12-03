import pathlib

def load(rel):
    p = pathlib.Path(rel)
    b = p.read_bytes()
    return p, b"\r\n" in b, b.decode("utf-8").replace("\r\n", "\n")

def save(p, crlf, s):
    if crlf:
        s = s.replace("\n", "\r\n")
    p.write_bytes(s.encode("utf-8"))
    print("wrote", p.name)

def rep(s, old, new, label, count=1):
    n = s.count(old)
    if n != count:
        raise SystemExit("FAIL %s: expected %d, found %d" % (label, count, n))
    return s.replace(old, new)

# ================================================================ D3D11 device
p, crlf, s = load("src/SurrealEngine/SurrealEngine/RenderDevice/D3D11/D3D11RenderDevice.cpp")

s = rep(s,
"\tCreatePixelShader(GIPass.GIComposite, \"GIPass.GIComposite\", \"shaders/GIComposite.frag\");",
"\tCreatePixelShader(GIPass.GIComposite, \"GIPass.GIComposite\", \"shaders/GIComposite.frag\");\n"
"\tCreatePixelShader(GIPass.GIAO, \"GIPass.GIAO\", \"shaders/GIAO.frag\");",
"create giao")

s = rep(s,
"\tpushconstants.HistoryParams = vec4(0.0f, 0.0f, 0.0f, 0.0f);\n\tGIFrameCounter++;",
"\tpushconstants.HistoryParams = vec4(0.0f, 0.0f, 0.0f, 0.0f);\n"
"\t// The baked volume, when the level produced one. Sampling it replaces the march entirely:\n"
"\t// the light lives in world space, so there is nothing here to follow the camera.\n"
"\tpushconstants.GridMin = vec4(IrradianceMin, IrradianceVolumeView ? 1.0f : 0.0f);\n"
"\tpushconstants.GridExtent = vec4(IrradianceExtent, GIAOStrength);\n"
"\tpushconstants.GridDims = vec4((float)IrradianceDims[0], (float)IrradianceDims[1], (float)IrradianceDims[2], 0.0f);\n"
"\tGIFrameCounter++;",
"grid constants")

s = rep(s,
"\t\tID3D11ShaderResourceView* srvs[4] = { SceneBuffers.PPImageShaderView[0].get(), SceneBuffers.DepthShaderView.get(),\n"
"\t\t\tSceneBuffers.GIBufferShaderView[historyIndex].get(), SceneBuffers.NormalShaderView.get() };",
"\t\tID3D11ShaderResourceView* srvs[5] = { SceneBuffers.PPImageShaderView[0].get(), SceneBuffers.DepthShaderView.get(),\n"
"\t\t\tSceneBuffers.GIBufferShaderView[historyIndex].get(), SceneBuffers.NormalShaderView.get(),\n"
"\t\t\tIrradianceVolumeView.get() };",
"srvs five")

s = rep(s,
"\t\tContext->PSSetShaderResources(0, 4, srvs);\n\t\tContext->Draw(6, 0);\n\t\tID3D11ShaderResourceView* nullsrvs[4] = { nullptr, nullptr, nullptr, nullptr };\n\t\tContext->PSSetShaderResources(0, 4, nullsrvs);",
"\t\tContext->PSSetShaderResources(0, 5, srvs);\n"
"\t\tContext->Draw(6, 0);\n"
"\t\tID3D11ShaderResourceView* nullsrvs[5] = { nullptr, nullptr, nullptr, nullptr, nullptr };\n"
"\t\tContext->PSSetShaderResources(0, 5, nullsrvs);",
"srvs five bind")

AO_PASS = (
"\t// Occlusion, as a multiply, before the indirect term is added. The baked volume gives the\n"
"\t// broad answer and the depth taps refine it with what the room is currently holding.\n"
"\tif (IrradianceVolumeView && GIPass.GIAO && GIAOStrength > 0.0f)\n"
"\t{\n"
"\t\tif (!GIAOBlendState)\n"
"\t\t{\n"
"\t\t\tD3D11_BLEND_DESC blendDesc = {};\n"
"\t\t\tblendDesc.RenderTarget[0].BlendEnable = TRUE;\n"
"\t\t\tblendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_DEST_COLOR;\n"
"\t\t\tblendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_ZERO;\n"
"\t\t\tblendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;\n"
"\t\t\tblendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;\n"
"\t\t\tblendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;\n"
"\t\t\tblendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;\n"
"\t\t\tblendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;\n"
"\t\t\tDevice->CreateBlendState(&blendDesc, GIAOBlendState.TypedInitPtr());\n"
"\t\t}\n"
"\t\tif (GIAOBlendState)\n"
"\t\t{\n"
"\t\t\tID3D11RenderTargetView* rtvs[1] = { SceneBuffers.PPImageView[0].get() };\n"
"\t\t\tID3D11ShaderResourceView* srvs[1] = { SceneBuffers.GIBufferShaderView[currentIndex].get() };\n"
"\t\t\tviewport.Width = (float)SceneBuffers.Width;\n"
"\t\t\tviewport.Height = (float)SceneBuffers.Height;\n"
"\t\t\tContext->OMSetRenderTargets(1, rtvs, nullptr);\n"
"\t\t\tContext->RSSetViewports(1, &viewport);\n"
"\t\t\tContext->OMSetBlendState(GIAOBlendState, nullptr, 0xffffffff);\n"
"\t\t\tContext->PSSetShader(GIPass.GIAO, nullptr, 0);\n"
"\t\t\tContext->PSSetShaderResources(0, 1, srvs);\n"
"\t\t\tContext->Draw(6, 0);\n"
"\t\t\tID3D11ShaderResourceView* nullsrvs[1] = { nullptr };\n"
"\t\t\tContext->PSSetShaderResources(0, 1, nullsrvs);\n"
"\t\t\tContext->OMSetBlendState(PresentPass.BlendState, nullptr, 0xffffffff);\n"
"\t\t}\n"
"\t}\n"
"\n"
"\t// Composite: add the indirect term over the scene, the same way bloom adds its glow.")

s = rep(s,
"\t// Composite: add the indirect term over the scene, the same way bloom adds its glow.",
AO_PASS, "ao pass")

IMPL = (
"\n"
"void D3D11RenderDevice::SetIrradianceGrid(const vec3& gridMin, const vec3& gridExtent, int dimX, int dimY, int dimZ, const uint8_t* rgba)\n"
"{\n"
"\tIrradianceVolume.reset();\n"
"\tIrradianceVolumeView.reset();\n"
"\tIrradianceDims[0] = IrradianceDims[1] = IrradianceDims[2] = 0;\n"
"\tif (!rgba || dimX < 2 || dimY < 2 || dimZ < 2)\n"
"\t\treturn;\n"
"\n"
"\tD3D11_TEXTURE3D_DESC desc = {};\n"
"\tdesc.Width = (UINT)dimX;\n"
"\tdesc.Height = (UINT)dimY;\n"
"\tdesc.Depth = (UINT)dimZ;\n"
"\tdesc.MipLevels = 1;\n"
"\tdesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;\n"
"\tdesc.Usage = D3D11_USAGE_IMMUTABLE;\n"
"\tdesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;\n"
"\n"
"\tD3D11_SUBRESOURCE_DATA data = {};\n"
"\tdata.pSysMem = rgba;\n"
"\tdata.SysMemPitch = (UINT)dimX * 4;\n"
"\tdata.SysMemSlicePitch = (UINT)dimX * (UINT)dimY * 4;\n"
"\n"
"\tif (FAILED(Device->CreateTexture3D(&desc, &data, IrradianceVolume.TypedInitPtr())))\n"
"\t{\n"
"\t\tLogMessage(\"irradiance grid: texture creation failed\");\n"
"\t\treturn;\n"
"\t}\n"
"\tSetDebugName(IrradianceVolume, \"IrradianceVolume\");\n"
"\n"
"\tD3D11_SHADER_RESOURCE_VIEW_DESC viewDesc = {};\n"
"\tviewDesc.Format = desc.Format;\n"
"\tviewDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE3D;\n"
"\tviewDesc.Texture3D.MipLevels = 1;\n"
"\tif (FAILED(Device->CreateShaderResourceView(IrradianceVolume, &viewDesc, IrradianceVolumeView.TypedInitPtr())))\n"
"\t{\n"
"\t\tIrradianceVolume.reset();\n"
"\t\treturn;\n"
"\t}\n"
"\n"
"\tIrradianceMin = gridMin;\n"
"\tIrradianceExtent = gridExtent;\n"
"\tIrradianceDims[0] = dimX;\n"
"\tIrradianceDims[1] = dimY;\n"
"\tIrradianceDims[2] = dimZ;\n"
)

s = s.rstrip("\n") + "\n" + IMPL
save(p, crlf, s)

# ================================================================ LightSystem.h
p, crlf, s = load("src/SurrealEngine/SurrealEngine/Light/LightSystem.h")
s = rep(s,
"\tint CollectSurfaceLights(const vec3& center, float radius, SurfaceLightSample* lights, int maxLights, bool specialLit);\n",
"\tint CollectSurfaceLights(const vec3& center, float radius, SurfaceLightSample* lights, int maxLights, bool specialLit);\n"
"\n"
"\t// Light baked once per level into a coarse world space volume. Indirect light in rgb, how\n"
"\t// open the point is in a. Built from the level's own static lights and BSP, so it costs a\n"
"\t// load time pass and nothing per frame.\n"
"\tstruct IrradianceVolume\n"
"\t{\n"
"\t\tvec3 Min;\n"
"\t\tvec3 Extent;\n"
"\t\tint Dims[3] = { 0, 0, 0 };\n"
"\t\tbool Valid = false;\n"
"\t\tstd::vector<uint8_t> Data;\n"
"\t};\n"
"\tvoid BuildIrradianceGrid();\n"
"\tIrradianceVolume Grid;\n",
"light header")
save(p, crlf, s)

# ================================================================ LightSystem.cpp
p, crlf, s = load("src/SurrealEngine/SurrealEngine/Light/LightSystem.cpp")

s = rep(s,
"#include \"Engine.h\"\n",
"#include \"Engine.h\"\n"
"#include \"Render/RenderSubsystem.h\"\n"
"#include \"Math/hsb.h\"\n"
"#include <chrono>\n",
"light includes")

s = rep(s,
"void LightSystem::OnMapLoaded()\n{\n",
"void LightSystem::OnMapLoaded()\n{\n"
"\t// The level's geometry and lights are final by now, which is the only moment the volume can\n"
"\t// be baked: after this every frame would have to rebuild it, and rebuilding it per frame is\n"
"\t// exactly what made the screen space attempt crawl.\n"
"\tBuildIrradianceGrid();\n"
"\n",
"onmap call")

BUILDER = r'''
void LightSystem::BuildIrradianceGrid()
{
	using clock = std::chrono::steady_clock;
	const auto started = clock::now();

	Grid.Valid = false;
	Grid.Data.clear();
	Grid.Dims[0] = Grid.Dims[1] = Grid.Dims[2] = 0;

	if (!engine || !engine->Level || !engine->Level->Model || !engine->render || !engine->render->Device)
		return;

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
					vec3 delta = light.Location - p;
					float distSqr = dot(delta, delta);
					if (distSqr > light.Radius * light.Radius)
						continue;
					if (engine->Level->Collision.TraceAnyHit(light.Location, p, nullptr, false, true, true))
						continue;
					sum += light.Color * LightDistanceFalloff(distSqr / (light.Radius * light.Radius));
				}
				direct[index] = sum;

				// How enclosed this point is: six axis probes out to a little over a cell. A
				// point in the middle of a room sees all six, a point in a corner sees few.
				int blocked = 0;
				for (int a = 0; a < 6; a++)
				{
					vec3 probe = p + axes[a] * (cellSize.x * 1.5f);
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
		vec3 c = bounce[i] * 1.6f;
		data[i * 4 + 0] = (uint8_t)std::clamp((int)(c.r * 255.0f), 0, 255);
		data[i * 4 + 1] = (uint8_t)std::clamp((int)(c.g * 255.0f), 0, 255);
		data[i * 4 + 2] = (uint8_t)std::clamp((int)(c.b * 255.0f), 0, 255);
		data[i * 4 + 3] = (uint8_t)std::clamp((int)(open[i] * 255.0f), 0, 255);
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
'''

s = s.rstrip("\n") + "\n" + BUILDER
save(p, crlf, s)

# ================================================================ Engine.cpp
p, crlf, s = load("src/SurrealEngine/SurrealEngine/Engine.cpp")

s = rep(s,
"\t// Forced off regardless of what an old ini says. See the settings page for the measurement.\n"
"\tconsoleGlobalIllumination = 0;\n",
"\tconsoleGlobalIllumination = atoi(packages->GetIniValue(\"user\", \"SurrealConsole\", \"GlobalIllumination\", \"0\").c_str());\n"
"\tconsoleGlobalIllumination = std::clamp(consoleGlobalIllumination, 0, 2);\n",
"ini restore")

s = rep(s,
"\t\taddItem(\"Back\", 18);",
"\t\t// Indirect light from a volume baked at level load in world space. Unlike the screen space\n"
"\t\t// attempt it cannot follow the camera, because the light is not in the frame.\n"
"\t\taddItem(\"Global illumination: \" + GILabel(consoleGlobalIllumination), 17);\n"
"\t\taddItem(\"Back\", 18);",
"row restore")

s = rep(s,
"\t\tdevice->GIStrength = consoleGlobalIllumination == 1 ? 0.25f : 0.5f;",
"\t\tdevice->GIStrength = consoleGlobalIllumination == 1 ? 0.5f : 1.0f;\n"
"\t\tdevice->GIAOStrength = consoleGlobalIllumination == 1 ? 0.25f : 0.45f;",
"startup strength")

s = rep(s,
"\t\twindow->GetRenderDevice()->GIStrength = level == 1 ? 0.25f : 0.5f;",
"\t\twindow->GetRenderDevice()->GIStrength = level == 1 ? 0.5f : 1.0f;\n"
"\t\twindow->GetRenderDevice()->GIAOStrength = level == 1 ? 0.25f : 0.45f;",
"apply strength")

save(p, crlf, s)
print("patched engine")
