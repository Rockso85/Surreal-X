import pathlib

ROOT = pathlib.Path("D:/Freebuff/UnrealGoldUWP")


def load(rel):
    p = ROOT / rel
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


# ------------------------------------------------------------------ header
p, crlf, s = load("src/SurrealEngine/SurrealEngine/RenderDevice/D3D11/D3D11RenderDevice.h")
s = rep(s,
"""		ComPtr<ID3D11ShaderResourceView> DepthShaderView;
""",
"""		ComPtr<ID3D11ShaderResourceView> DepthShaderView;
		// View space surface normal of the scene pass, so the GI gather does not have to guess one
		// from depth derivatives. Only bound while global illumination is on.
		ComPtr<ID3D11Texture2D> NormalBuffer;
		ComPtr<ID3D11RenderTargetView> NormalBufferView;
		ComPtr<ID3D11ShaderResourceView> NormalShaderView;
""", "normal buffer members")
save(p, crlf, s)

# ------------------------------------------------------------------ scene shader
p, crlf, s = load("src/SurrealEngine/SurrealEngine/RenderDevice/D3D11/D3D11FileResource.cpp")
s = rep(s,
"""			struct Output
			{
				float4 outColor : SV_Target0;
				uint outHitIndex : SV_Target1;
""",
"""			struct Output
			{
				float4 outColor : SV_Target0;
				uint outHitIndex : SV_Target1;
				float4 outNormal : SV_Target2;	// view space surface normal, encoded
""", "normal output")

s = rep(s,
"""				output.outHitIndex = input.hitIndex;
				return output;
""",
"""				output.outHitIndex = input.hitIndex;
				// The geometric normal, before any bump or relief detail: that is what a bounce ray
				// needs, and bump noise in it would show up as grain in the gather.
				output.outNormal = float4(normalize(input.viewNormal) * 0.5 + 0.5, 1.0);
				return output;
""", "normal write")

# ---------------------------------------------------------------- gi gather uses it
s = rep(s,
"""			Texture2D<float4> texHistory;
""",
"""			Texture2D<float4> texHistory;
			Texture2D<float4> texNormal;
""", "normal texture")

s = rep(s,
"""			Output main(Input input)
			{
				Output output;
				float2 uv = input.texCoord;
				float depth = sampleDepth(uv);
""",
"""			float3 sampleNormal(float2 uv)
			{
				int2 p = clamp(int2(uv * Screen.zw), int2(0, 0), int2(Screen.zw) - 1);
				float3 n = texNormal.Load(int3(p, 0)).xyz * 2.0 - 1.0;
				float len = length(n);
				return len > 1e-4 ? n / len : float3(0.0, 0.0, -1.0);
			}

			Output main(Input input)
			{
				Output output;
				float2 uv = input.texCoord;
				float depth = sampleDepth(uv);
""", "normal sampler")

s = rep(s,
"""				float3 n = normalAt(uv, pos, texel);
""",
"""				// Straight from the surface pass. A normal fitted from four depth taps is wrong at
				// every curved edge, and wrong normals are exactly what made this noisy.
				float3 n = sampleNormal(uv);
""", "centre normal")

s = rep(s,
"""							float3 hitNormal = normalAt(huv, hp, texel);
""",
"""							float3 hitNormal = sampleNormal(huv);
""", "hit normal")

s = rep(s,
"""				indirect += min(tex.SampleLevel(samplerTex, huv, 0).rgb, float3(1.0, 1.0, 1.0)) *
""",
"""				indirect += min(tex.SampleLevel(samplerTex, huv, 0).rgb, float3(1.0, 1.0, 1.0)) *
""", "noop", count=1)
save(p, crlf, s)

# ------------------------------------------------------------------ device
p, crlf, s = load("src/SurrealEngine/SurrealEngine/RenderDevice/D3D11/D3D11RenderDevice.cpp")

# clears / resets
s = rep(s,
"""	SceneBuffers.GIBufferShaderView.reset();
""",
"""	SceneBuffers.NormalShaderView.reset();
	SceneBuffers.NormalBufferView.reset();
	SceneBuffers.NormalBuffer.reset();
	SceneBuffers.GIBufferShaderView.reset();
""", "reset normal", count=2)

# creation, next to the colour buffer views
s = rep(s,
"""	for (int i = 0; i < 2; i++)
	{
		result = Device->CreateRenderTargetView(SceneBuffers.PPImage[i], nullptr, SceneBuffers.PPImageView[i].TypedInitPtr());
""",
"""	// Normal target: same size and sample count as the colour buffer, since it is drawn alongside
	// it and everything bound together must match.
	{
		texDesc = {};
		texDesc.Usage = D3D11_USAGE_DEFAULT;
		texDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
		texDesc.Width = width;
		texDesc.Height = height;
		texDesc.MipLevels = 1;
		texDesc.ArraySize = 1;
		texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		texDesc.SampleDesc.Count = SceneBuffers.Multisample;
		texDesc.SampleDesc.Quality = SceneBuffers.Multisample > 1 ? D3D11_STANDARD_MULTISAMPLE_PATTERN : 0;
		result = Device->CreateTexture2D(&texDesc, nullptr, SceneBuffers.NormalBuffer.TypedInitPtr());
		ThrowIfFailed(result, "CreateTexture2D(NormalBuffer) failed");
		SetDebugName(SceneBuffers.NormalBuffer, "SceneBuffers.NormalBuffer");

		result = Device->CreateRenderTargetView(SceneBuffers.NormalBuffer, nullptr, SceneBuffers.NormalBufferView.TypedInitPtr());
		ThrowIfFailed(result, "CreateRenderTargetView(NormalBuffer) failed");
		SetDebugName(SceneBuffers.NormalBufferView, "SceneBuffers.NormalBufferView");

		result = Device->CreateShaderResourceView(SceneBuffers.NormalBuffer, nullptr, SceneBuffers.NormalShaderView.TypedInitPtr());
		ThrowIfFailed(result, "CreateShaderResourceView(NormalBuffer) failed");
		SetDebugName(SceneBuffers.NormalShaderView, "SceneBuffers.NormalShaderView");
	}

	for (int i = 0; i < 2; i++)
	{
		result = Device->CreateRenderTargetView(SceneBuffers.PPImage[i], nullptr, SceneBuffers.PPImageView[i].TypedInitPtr());
""", "create normal")

# blend states: the third target needs an explicit entry, since independent blending is on
s = rep(s,
"""		blendDesc.RenderTarget[1].BlendEnable = FALSE;
		blendDesc.RenderTarget[1].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
""",
"""		blendDesc.RenderTarget[1].BlendEnable = FALSE;
		blendDesc.RenderTarget[1].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		// The normal target must not blend, and with independent blending on it only gets a write
		// mask if it is set here.
		blendDesc.RenderTarget[2].BlendEnable = FALSE;
		blendDesc.RenderTarget[2].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
""", "blend sites", count=4)

# scene pass binding
s = rep(s,
"""	ID3D11RenderTargetView* views[2] = { SceneBuffers.ColorBufferView, SceneBuffers.HitBufferView };
	Context->ClearRenderTargetView(SceneBuffers.ColorBufferView, color);
	Context->ClearRenderTargetView(SceneBuffers.HitBufferView, zero);
	Context->ClearDepthStencilView(SceneBuffers.DepthBufferView, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
	Context->OMSetRenderTargets(2, views, SceneBuffers.DepthBufferView);
""",
"""	ID3D11RenderTargetView* views[3] = { SceneBuffers.ColorBufferView, SceneBuffers.HitBufferView, SceneBuffers.NormalBufferView };
	Context->ClearRenderTargetView(SceneBuffers.ColorBufferView, color);
	Context->ClearRenderTargetView(SceneBuffers.HitBufferView, zero);
	int targetCount = 2;
	// Only bound when the gather will read it: the shader writes SV_Target2 either way, and an
	// unbound target costs nothing.
	if (PackGI && SceneBuffers.NormalBufferView)
	{
		FLOAT flat[4] = { 0.5f, 0.5f, 0.5f, 1.0f };
		Context->ClearRenderTargetView(SceneBuffers.NormalBufferView, flat);
		targetCount = 3;
	}
	Context->ClearDepthStencilView(SceneBuffers.DepthBufferView, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
	Context->OMSetRenderTargets(targetCount, views, SceneBuffers.DepthBufferView);
""", "bind normal")

# gather binds the normal view as t3
s = rep(s,
"""		ID3D11ShaderResourceView* srvs[3] = { SceneBuffers.PPImageShaderView[0].get(), SceneBuffers.DepthShaderView.get(),
			SceneBuffers.GIBufferShaderView[historyIndex].get() };
""",
"""		ID3D11ShaderResourceView* srvs[4] = { SceneBuffers.PPImageShaderView[0].get(), SceneBuffers.DepthShaderView.get(),
			SceneBuffers.GIBufferShaderView[historyIndex].get(), SceneBuffers.NormalShaderView.get() };
""", "gather srvs")

s = rep(s,
"""		Context->PSSetShaderResources(0, 3, srvs);
		Context->Draw(6, 0);
		ID3D11ShaderResourceView* nullsrvs[3] = { nullptr, nullptr, nullptr };
		Context->PSSetShaderResources(0, 3, nullsrvs);
""",
"""		Context->PSSetShaderResources(0, 4, srvs);
		Context->Draw(6, 0);
		ID3D11ShaderResourceView* nullsrvs[4] = { nullptr, nullptr, nullptr, nullptr };
		Context->PSSetShaderResources(0, 4, nullsrvs);
""", "gather bind")
save(p, crlf, s)
print("patched")
