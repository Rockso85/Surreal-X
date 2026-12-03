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

# ---------------------------------------------------------------- RenderDevice.h
p, crlf, s = load("src/SurrealEngine/SurrealEngine/RenderDevice/RenderDevice.h")
s = rep(s,
"\tvirtual void SetGlobalIlluminationEnabled(bool enabled) {}\t// may rebuild scene buffers\n",
"\tvirtual void SetGlobalIlluminationEnabled(bool enabled) {}\t// may rebuild scene buffers\n"
"\n"
"\t// A coarse volume of light baked at level load in world space, RGBA8: rgb is the light\n"
"\t// arriving at the point, a is how open it is. Null data clears it.\n"
"\tvirtual void SetIrradianceGrid(const vec3& gridMin, const vec3& gridExtent, int dimX, int dimY, int dimZ, const uint8_t* rgba) {}\n",
"renderdevice virtual")
s = rep(s, "\tfloat GIStrength = 0.5f;\n",
"\tfloat GIStrength = 0.5f;\n"
"\tfloat GIAOStrength = 0.0f;\t// how far the baked and screen space occlusion darken the image\n",
"ao strength")
save(p, crlf, s)

# ---------------------------------------------------------------- D3D11RenderDevice.h
p, crlf, s = load("src/SurrealEngine/SurrealEngine/RenderDevice/D3D11/D3D11RenderDevice.h")
s = rep(s,
"\tvec4 HistoryParams;\t// x = history valid, y = how much of it to keep\n};",
"\tvec4 HistoryParams;\t// x = history valid, y = how much of it to keep\n"
"\tvec4 GridMin;\t\t// xyz = world min of the volume, w = 1 when it exists\n"
"\tvec4 GridExtent;\t// xyz = world extent, w = ambient occlusion strength\n"
"\tvec4 GridDims;\t\t// xyz = resolution\n};",
"gi constants")
s = rep(s,
"\t\tComPtr<ID3D11PixelShader> GIDenoiseV;\n\t\tComPtr<ID3D11Buffer> GIConstantBuffer;",
"\t\tComPtr<ID3D11PixelShader> GIDenoiseV;\n"
"\t\tComPtr<ID3D11PixelShader> GIAO;\n"
"\t\tComPtr<ID3D11Buffer> GIConstantBuffer;",
"giao shader member")
s = rep(s,
"\tstd::unique_ptr<D3D11TextureManager> Textures;",
"\tComPtr<ID3D11Texture3D> IrradianceVolume;\n"
"\tComPtr<ID3D11ShaderResourceView> IrradianceVolumeView;\n"
"\tComPtr<ID3D11BlendState> GIAOBlendState;\n"
"\tvec3 IrradianceMin;\n"
"\tvec3 IrradianceExtent;\n"
"\tint IrradianceDims[3] = { 0, 0, 0 };\n"
"\n"
"\tstd::unique_ptr<D3D11TextureManager> Textures;",
"volume members")
save(p, crlf, s)

# ---------------------------------------------------------------- shaders
p, crlf, s = load("src/SurrealEngine/SurrealEngine/RenderDevice/D3D11/D3D11FileResource.cpp")

s = rep(s,
"\t\t\t\tfloat4x4 ProjectionPrev;\n"
"\t\t\t\tfloat4 HistoryParams;\t// x = history valid, y = how much to keep\n"
"\t\t\t}\n"
"\n"
"\t\t\tSamplerState samplerTex\n"
"\t\t\t{\n"
"\t\t\t\tFilter = MIN_MAG_MIP_LINEAR;\n"
"\t\t\t\tAddressU = Clamp;\n"
"\t\t\t\tAddressV = Clamp;\n"
"\t\t\t};\n"
"\n"
"\t\t\t// Register order matters: t0 = scene colour, t1 = depth, t2 = history.",
"\t\t\t\tfloat4x4 ProjectionPrev;\n"
"\t\t\t\tfloat4 HistoryParams;\t// x = history valid, y = how much to keep\n"
"\t\t\t\tfloat4 GridMin;\t\t// xyz = world min, w = volume present\n"
"\t\t\t\tfloat4 GridExtent;\t// xyz = world extent, w = occlusion strength\n"
"\t\t\t\tfloat4 GridDims;\n"
"\t\t\t}\n"
"\n"
"\t\t\tSamplerState samplerTex\n"
"\t\t\t{\n"
"\t\t\t\tFilter = MIN_MAG_MIP_LINEAR;\n"
"\t\t\t\tAddressU = Clamp;\n"
"\t\t\t\tAddressV = Clamp;\n"
"\t\t\t};\n"
"\n"
"\t\t\t// Register order matters: t0 = scene colour, t1 = depth, t2 = history.",
"gi frag constants")

s = rep(s,
"\t\t\tTexture2D<float4> texHistory;\n\t\t\tTexture2D<float4> texNormal;\n",
"\t\t\tTexture2D<float4> texHistory;\n"
"\t\t\tTexture2D<float4> texNormal;\n"
"\n"
"\t\t\t// The level's baked irradiance volume, sampled by world position.\n"
"\t\t\tTexture3D<float4> texGrid : register(t4);\n"
"\t\t\tSamplerState samplerGrid : register(s1)\n"
"\t\t\t{\n"
"\t\t\t\tFilter = MIN_MAG_MIP_LINEAR;\n"
"\t\t\t\tAddressU = Clamp;\n"
"\t\t\t\tAddressV = Clamp;\n"
"\t\t\t\tAddressW = Clamp;\n"
"\t\t\t};\n",
"gi frag volume")

s = rep(s,
"\t\t\tOutput main(Input input)\n"
"\t\t\t{\n"
"\t\t\t\tOutput output;\n"
"\t\t\t\tfloat2 uv = input.texCoord;\n"
"\t\t\t\tfloat depth = sampleDepth(uv);",
"\t\t\t// Contact occlusion from the depth buffer alone. Eight taps on a fixed disc, so the\n"
"\t\t\t// pattern is the same in every frame and nothing crawls. The volume knows the room;\n"
"\t\t\t// this knows what the room is currently holding.\n"
"\t\t\tfloat screenSpaceOcclusion(float2 uv, float3 pos, float3 n)\n"
"\t\t\t{\n"
"\t\t\t\tfloat2 disc[8] = {\n"
"\t\t\t\t\tfloat2(0.32, 0.00), float2(-0.32, 0.00), float2(0.00, 0.32), float2(0.00, -0.32),\n"
"\t\t\t\t\tfloat2(0.23, 0.23), float2(-0.23, 0.23), float2(0.23, -0.23), float2(-0.23, -0.23)\n"
"\t\t\t\t};\n"
"\t\t\t\tfloat radius = clamp(abs(pos.z) * 0.09, 8.0, 64.0);\n"
"\t\t\t\tfloat2 stepUv = radius / max(abs(pos.z) * 2.0 * ProjParams.z, 0.001);\n"
"\t\t\t\tfloat occluded = 0.0;\n"
"\t\t\t\tfor (int i = 0; i < 8; i++)\n"
"\t\t\t\t{\n"
"\t\t\t\t\tfloat2 suv = uv + disc[i] * stepUv;\n"
"\t\t\t\t\tfloat sd = sampleDepth(suv);\n"
"\t\t\t\t\tif (sd >= 0.9999 || sd <= 0.0)\n"
"\t\t\t\t\t\tcontinue;\n"
"\t\t\t\t\tfloat3 d = viewPosFromDepth(suv, sd) - pos;\n"
"\t\t\t\t\tfloat dist = length(d);\n"
"\t\t\t\t\tif (dist < 0.01 || dist > radius)\n"
"\t\t\t\t\t\tcontinue;\n"
"\t\t\t\t\tfloat facing = dot(n, d / dist);\n"
"\t\t\t\t\tif (facing > 0.0)\n"
"\t\t\t\t\t\toccluded += facing * saturate(1.0 - dist / radius);\n"
"\t\t\t\t}\n"
"\t\t\t\treturn saturate(1.0 - occluded * 0.55);\n"
"\t\t\t}\n"
"\n"
"\t\t\tOutput main(Input input)\n"
"\t\t\t{\n"
"\t\t\t\tOutput output;\n"
"\t\t\t\tfloat2 uv = input.texCoord;\n"
"\t\t\t\tfloat depth = sampleDepth(uv);",
"ssao helper")

s = rep(s,
"\t\t\t\tfloat3 pos = viewPosFromDepth(uv, depth);\n"
"\t\t\t\tfloat2 texel = 1.0 / Screen.zw;\n",
"\t\t\t\tfloat3 pos = viewPosFromDepth(uv, depth);\n"
"\t\t\t\tfloat2 texel = 1.0 / Screen.zw;\n"
"\n"
"\t\t\t\t// The baked volume. Its light was computed once, in world space, from the level's\n"
"\t\t\t\t// own lights and geometry, so it cannot follow the camera, and nothing in it is\n"
"\t\t\t\t// rebuilt per frame, so it cannot flicker.\n"
"\t\t\t\tif (GridMin.w > 0.5)\n"
"\t\t\t\t{\n"
"\t\t\t\t\tfloat3 world = mul(CameraToWorld, float4(pos, 1.0)).xyz;\n"
"\t\t\t\t\tfloat3 cellUv = (world - GridMin.xyz) / max(GridExtent.xyz, float3(1.0, 1.0, 1.0));\n"
"\t\t\t\t\tfloat4 cell = texGrid.SampleLevel(samplerGrid, cellUv, 0);\n"
"\t\t\t\t\tfloat3 n = sampleNormal(uv, pos, texel);\n"
"\t\t\t\t\tfloat ssao = screenSpaceOcclusion(uv, pos, n);\n"
"\t\t\t\t\tfloat open = saturate(cell.a) * lerp(1.0, ssao, 0.75);\n"
"\t\t\t\t\toutput.outColor = float4(saturate(cell.rgb), saturate(open));\n"
"\t\t\t\t\treturn output;\n"
"\t\t\t\t}\n",
"grid branch")

s = rep(s,
"\t\t\t\tfloat4 Screen;\n"
"\t\t\t}\n"
"\n"
"\t\t\tSamplerState samplerTex\n"
"\t\t\t{\n"
"\t\t\t\tFilter = MIN_MAG_MIP_LINEAR;\n"
"\t\t\t\tAddressU = Clamp;\n"
"\t\t\t\tAddressV = Clamp;\n"
"\t\t\t};\n"
"\n"
"\t\t\tTexture2D tex;\n"
"\t\t\tTexture2D<float> texDepth;",
"\t\t\t\tfloat4 Screen;\n"
"\t\t\t\tfloat4x4 CameraToWorld;\n"
"\t\t\t\tfloat4x4 WorldToViewPrev;\n"
"\t\t\t\tfloat4x4 ProjectionPrev;\n"
"\t\t\t\tfloat4 HistoryParams;\n"
"\t\t\t\tfloat4 GridMin;\n"
"\t\t\t\tfloat4 GridExtent;\n"
"\t\t\t\tfloat4 GridDims;\n"
"\t\t\t}\n"
"\n"
"\t\t\tSamplerState samplerTex\n"
"\t\t\t{\n"
"\t\t\t\tFilter = MIN_MAG_MIP_LINEAR;\n"
"\t\t\t\tAddressU = Clamp;\n"
"\t\t\t\tAddressV = Clamp;\n"
"\t\t\t};\n"
"\n"
"\t\t\tTexture2D tex;\n"
"\t\t\tTexture2D<float> texDepth;",
"composite constants")

GIAO = (
"\telse if (filename == \"shaders/GIAO.frag\")\n"
"\t{\n"
"\t\treturn R\"(\n"
"\t\t\tstruct Input\n"
"\t\t\t{\n"
"\t\t\t\tfloat4 fragCoord : SV_Position;\n"
"\t\t\t\tfloat2 texCoord : PixelTexCoord;\n"
"\t\t\t};\n"
"\n"
"\t\t\tstruct Output\n"
"\t\t\t{\n"
"\t\t\t\tfloat4 outColor : SV_Target;\n"
"\t\t\t};\n"
"\n"
"\t\t\tcbuffer GIPushConstants\n"
"\t\t\t{\n"
"\t\t\t\tfloat4x4 ViewToClip;\n"
"\t\t\t\tfloat4 ProjParams;\n"
"\t\t\t\tfloat4 GIParams;\n"
"\t\t\t\tfloat4 Screen;\n"
"\t\t\t\tfloat4x4 CameraToWorld;\n"
"\t\t\t\tfloat4x4 WorldToViewPrev;\n"
"\t\t\t\tfloat4x4 ProjectionPrev;\n"
"\t\t\t\tfloat4 HistoryParams;\n"
"\t\t\t\tfloat4 GridMin;\n"
"\t\t\t\tfloat4 GridExtent;\n"
"\t\t\t\tfloat4 GridDims;\n"
"\t\t\t}\n"
"\n"
"\t\t\tSamplerState samplerTex\n"
"\t\t\t{\n"
"\t\t\t\tFilter = MIN_MAG_MIP_LINEAR;\n"
"\t\t\t\tAddressU = Clamp;\n"
"\t\t\t\tAddressV = Clamp;\n"
"\t\t\t};\n"
"\n"
"\t\t\t// Alpha of the gi buffer is how open the surface is, one below any occlusion.\n"
"\t\t\tTexture2D tex;\n"
"\n"
"\t\t\tOutput main(Input input)\n"
"\t\t\t{\n"
"\t\t\t\tOutput output;\n"
"\t\t\t\tfloat open = saturate(tex.SampleLevel(samplerTex, input.texCoord, 0).a);\n"
"\t\t\t\t// Drawn with a multiply blend: one leaves the pixel alone, less than one darkens it.\n"
"\t\t\t\tfloat ao = lerp(1.0, open, saturate(GridExtent.w));\n"
"\t\t\t\toutput.outColor = float4(ao, ao, ao, 1.0);\n"
"\t\t\t\treturn output;\n"
"\t\t\t}\n"
"\t\t)\";\n"
"\t}\n"
"\telse if (filename == \"shaders/GIDenoise.frag\")")

s = rep(s, "\telse if (filename == \"shaders/GIDenoise.frag\")", GIAO, "giao shader")
save(p, crlf, s)
print("patched")
