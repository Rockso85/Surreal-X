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
"""		// Screen-space global illumination: half resolution ray march, added over the scene.
		ComPtr<ID3D11Texture2D> GIBuffer;
		ComPtr<ID3D11RenderTargetView> GIBufferView;
		ComPtr<ID3D11ShaderResourceView> GIBufferShaderView;
""",
"""		// Screen-space global illumination: half resolution ray march, added over the scene.
		// Two of them: last frame's result is reprojected and reused as history, which is what
		// stops the term from being rebuilt out of only what this frame happens to see.
		ComPtr<ID3D11Texture2D> GIBuffer[2];
		ComPtr<ID3D11RenderTargetView> GIBufferView[2];
		ComPtr<ID3D11ShaderResourceView> GIBufferShaderView[2];
		int GIBufferIndex = 0;
""", "buffer arrays")

s = rep(s,
"""	vec4 Screen;		// xy = gi buffer size, zw = scene size
};
""",
"""	vec4 Screen;		// xy = gi buffer size, zw = scene size
	mat4 CameraToWorld;
	mat4 WorldToViewPrev;
	mat4 ProjectionPrev;
	vec4 HistoryParams;	// x = history valid, y = how much of it to keep
};
""", "push constants")

s = rep(s,
"""	int GIFrameCounter = 0;
""",
"""	int GIFrameCounter = 0;
	mat4 GIPrevWorldToView = mat4::identity();
	mat4 GIPrevProjection = mat4::identity();
	bool GIPrevValid = false;
""", "prev matrices")
save(p, crlf, s)

# ------------------------------------------------------------------ shader
p, crlf, s = load("src/SurrealEngine/SurrealEngine/RenderDevice/D3D11/D3D11FileResource.cpp")

s = rep(s,
"""				float4 Screen;		// xy = gi size, zw = scene size
			}
""",
"""				float4 Screen;		// xy = gi size, zw = scene size
				float4x4 CameraToWorld;
				float4x4 WorldToViewPrev;
				float4x4 ProjectionPrev;
				float4 HistoryParams;	// x = history valid, y = how much to keep
			}
""", "shader cbuffer")

s = rep(s,
"""			Texture2D tex;
""",
"""			Texture2D tex;
			Texture2D<float4> texHistory;
""", "history texture")

# Nothing drawn or a silhouette: store depth 0 so the history test rejects the pixel next frame.
s = rep(s,
"""					output.outColor = float4(0.0, 0.0, 0.0, 1.0);
""",
"""					output.outColor = float4(0.0, 0.0, 0.0, 0.0);
""", "zero alpha", count=2)

s = rep(s,
"""				float divisor = max(hits, 2.0);
				float confidence = saturate(hits * 0.25);
				float3 gi = saturate(indirect / divisor * confidence * 10.0);
				output.outColor = float4(gi, 1.0);
				return output;
""",
"""				float divisor = max(hits, 2.0);
				float confidence = saturate(hits * 0.25);
				float3 gi = saturate(indirect / divisor * confidence * 10.0);

				// Reproject last frame's value for this surface and keep most of it. Without this
				// the term is rebuilt from scratch every frame out of whatever the camera happens
				// to see, which is exactly why it appeared to travel with the view.
				if (HistoryParams.x > 0.5)
				{
					float3 world = mul(CameraToWorld, float4(pos, 1.0)).xyz;
					float4 prevView = mul(WorldToViewPrev, float4(world, 1.0));
					float4 prevClip = mul(ProjectionPrev, prevView);
					if (prevClip.w > 0.0)
					{
						float2 prevUv = float2(prevClip.x / prevClip.w * 0.5 + 0.5, 0.5 - prevClip.y / prevClip.w * 0.5);
						if (prevUv.x >= 0.0 && prevUv.x <= 1.0 && prevUv.y >= 0.0 && prevUv.y <= 1.0)
						{
							float4 history = texHistory.SampleLevel(samplerTex, prevUv, 0);
							// Alpha is the view depth of the surface that produced the history value.
							// If it does not match where this pixel was, the surface was not visible
							// last frame and there is nothing valid to reuse.
							float tolerance = max(abs(prevView.z) * 0.05, 2.0);
							if (history.a > 0.0 && abs(history.a - prevView.z) < tolerance)
								gi = lerp(gi, history.rgb, saturate(HistoryParams.y));
						}
					}
				}

				output.outColor = float4(gi, pos.z);
				return output;
""", "reprojection")
save(p, crlf, s)

# ------------------------------------------------------------------ device
p, crlf, s = load("src/SurrealEngine/SurrealEngine/RenderDevice/D3D11/D3D11RenderDevice.cpp")

# resets (two sites)
s = rep(s,
"""	SceneBuffers.GIBufferShaderView.reset();
	SceneBuffers.GIBufferView.reset();
	SceneBuffers.GIBuffer.reset();
""",
"""	for (int i = 0; i < 2; i++)
	{
		SceneBuffers.GIBufferShaderView[i].reset();
		SceneBuffers.GIBufferView[i].reset();
		SceneBuffers.GIBuffer[i].reset();
	}
	SceneBuffers.GIBufferIndex = 0;
""", "reset arrays", count=2)

# creation
s = rep(s,
"""	result = Device->CreateTexture2D(&texDesc, nullptr, SceneBuffers.GIBuffer.TypedInitPtr());
	ThrowIfFailed(result, "CreateTexture2D(GIBuffer) failed");
	SetDebugName(SceneBuffers.GIBuffer, "SceneBuffers.GIBuffer");

	result = Device->CreateRenderTargetView(SceneBuffers.GIBuffer, nullptr, SceneBuffers.GIBufferView.TypedInitPtr());
	ThrowIfFailed(result, "CreateRenderTargetView(GIBuffer) failed");
	SetDebugName(SceneBuffers.GIBufferView, "SceneBuffers.GIBufferView");

	result = Device->CreateShaderResourceView(SceneBuffers.GIBuffer, nullptr, SceneBuffers.GIBufferShaderView.TypedInitPtr());
	ThrowIfFailed(result, "CreateShaderResourceView(GIBuffer) failed");
	SetDebugName(SceneBuffers.GIBufferShaderView, "SceneBuffers.GIBufferShaderView");
""",
"""	const float zeroColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	for (int i = 0; i < 2; i++)
	{
		result = Device->CreateTexture2D(&texDesc, nullptr, SceneBuffers.GIBuffer[i].TypedInitPtr());
		ThrowIfFailed(result, "CreateTexture2D(GIBuffer) failed");
		SetDebugName(SceneBuffers.GIBuffer[i], "SceneBuffers.GIBuffer");

		result = Device->CreateRenderTargetView(SceneBuffers.GIBuffer[i], nullptr, SceneBuffers.GIBufferView[i].TypedInitPtr());
		ThrowIfFailed(result, "CreateRenderTargetView(GIBuffer) failed");
		SetDebugName(SceneBuffers.GIBufferView[i], "SceneBuffers.GIBufferView");

		result = Device->CreateShaderResourceView(SceneBuffers.GIBuffer[i], nullptr, SceneBuffers.GIBufferShaderView[i].TypedInitPtr());
		ThrowIfFailed(result, "CreateShaderResourceView(GIBuffer) failed");
		SetDebugName(SceneBuffers.GIBufferShaderView[i], "SceneBuffers.GIBufferShaderView");

		// Cleared depth of zero tells the history test there is nothing to reuse.
		Context->ClearRenderTargetView(SceneBuffers.GIBufferView[i], zeroColor);
	}
	SceneBuffers.GIBufferIndex = 0;
	GIPrevValid = false;
""", "create arrays")

# inverse helper
s = rep(s,
"""// IEEE half to float. The GI buffer is R16G16B16A16_FLOAT and the readback has to interpret it.
""",
"""// 4x4 inverse by cofactor expansion. The math library has an inverse for mat3 only, and
// reprojection needs the camera to world direction.
static mat4 InvertMatrix(const mat4& m)
{
	float a[16];
	for (int i = 0; i < 16; i++)
		a[i] = m[i];

	float inv[16];
	inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] + a[9] * a[7] * a[14] + a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
	inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] - a[8] * a[7] * a[14] - a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
	inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] + a[8] * a[7] * a[13] + a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
	inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] - a[8] * a[6] * a[13] - a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
	inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] - a[9] * a[3] * a[14] - a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
	inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] + a[8] * a[3] * a[14] + a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
	inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] - a[8] * a[3] * a[13] - a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
	inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] + a[8] * a[2] * a[13] + a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
	inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] + a[5] * a[3] * a[14] + a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
	inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] - a[4] * a[3] * a[14] - a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
	inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] + a[4] * a[3] * a[13] + a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
	inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] - a[4] * a[2] * a[13] - a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
	inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] - a[5] * a[3] * a[10] - a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
	inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] + a[4] * a[3] * a[10] + a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
	inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] - a[4] * a[3] * a[9] - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
	inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] + a[4] * a[2] * a[9] + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];

	float det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
	if (det > -1e-12f && det < 1e-12f)
		return mat4::identity();

	det = 1.0f / det;
	for (int i = 0; i < 16; i++)
		inv[i] *= det;
	return mat4::from_values(inv);
}

// IEEE half to float. The GI buffer is R16G16B16A16_FLOAT and the readback has to interpret it.
""", "inverse helper")

# guard
s = rep(s,
"""	if (!SceneBuffers.GIBuffer || !SceneBuffers.DepthShaderView)
	{
		if (!GILogged)
		{
			GILogged = true;
			LogMessage(std::string("GI: skipped, buffers ") + (SceneBuffers.GIBuffer ? "ready" : "missing") +
				", depth " + (SceneBuffers.DepthShaderView ? "ready" : "unreadable"));
		}
		return;
	}
""",
"""	if (!SceneBuffers.GIBuffer[0] || !SceneBuffers.DepthShaderView)
	{
		if (!GILogged)
		{
			GILogged = true;
			LogMessage(std::string("GI: skipped, buffers ") + (SceneBuffers.GIBuffer[0] ? "ready" : "missing") +
				", depth " + (SceneBuffers.DepthShaderView ? "ready" : "unreadable"));
		}
		return;
	}
""", "guard")

# push constants
s = rep(s,
"""	pushconstants.Screen = vec4((float)SceneBuffers.GIBufferSizeX, (float)SceneBuffers.GIBufferSizeY,
		(float)SceneBuffers.Width, (float)SceneBuffers.Height);
""",
"""	pushconstants.Screen = vec4((float)SceneBuffers.GIBufferSizeX, (float)SceneBuffers.GIBufferSizeY,
		(float)SceneBuffers.Width, (float)SceneBuffers.Height);
	pushconstants.CameraToWorld = InvertMatrix(CurrentFrame->WorldToView);
	pushconstants.WorldToViewPrev = GIPrevWorldToView;
	pushconstants.ProjectionPrev = GIPrevProjection;
	// Most of the previous frame's value is kept while the surface stays visible, which is what
	// removes the sense of the light being attached to the view.
	pushconstants.HistoryParams = vec4(GIPrevValid ? 1.0f : 0.0f, 0.85f, 0.0f, 0.0f);
""", "push matrices")

# march + composite + readback indices
s = rep(s,
"""	// The march: scene colour and depth in, indirect light out.
	{
		ID3D11RenderTargetView* rtvs[1] = { SceneBuffers.GIBufferView.get() };
		ID3D11ShaderResourceView* srvs[2] = { SceneBuffers.PPImageShaderView[0].get(), SceneBuffers.DepthShaderView.get() };
""",
"""	const int currentIndex = SceneBuffers.GIBufferIndex;
	const int historyIndex = 1 - currentIndex;

	// The march: scene colour and depth in, indirect light out, last frame's result as history.
	{
		ID3D11RenderTargetView* rtvs[1] = { SceneBuffers.GIBufferView[currentIndex].get() };
		ID3D11ShaderResourceView* srvs[3] = { SceneBuffers.PPImageShaderView[0].get(), SceneBuffers.DepthShaderView.get(),
			SceneBuffers.GIBufferShaderView[historyIndex].get() };
""", "march indices")

s = rep(s,
"""		Context->PSSetShaderResources(0, 2, srvs);
		Context->Draw(6, 0);
		ID3D11ShaderResourceView* nullsrvs[2] = { nullptr, nullptr };
		Context->PSSetShaderResources(0, 2, nullsrvs);
""",
"""		Context->PSSetShaderResources(0, 3, srvs);
		Context->Draw(6, 0);
		ID3D11ShaderResourceView* nullsrvs[3] = { nullptr, nullptr, nullptr };
		Context->PSSetShaderResources(0, 3, nullsrvs);
""", "march bind")

s = rep(s,
"""		ID3D11ShaderResourceView* srvs[2] = { SceneBuffers.GIBufferShaderView.get(), SceneBuffers.DepthShaderView.get() };
""",
"""		ID3D11ShaderResourceView* srvs[2] = { SceneBuffers.GIBufferShaderView[currentIndex].get(), SceneBuffers.DepthShaderView.get() };
""", "composite srv")

s = rep(s,
"""	if (GIDebugPending && SceneBuffers.GIBuffer)
	{
		GIDebugPending = false;
		D3D11_TEXTURE2D_DESC desc = {};
		SceneBuffers.GIBuffer->GetDesc(&desc);
""",
"""	if (GIDebugPending && SceneBuffers.GIBuffer[currentIndex])
	{
		GIDebugPending = false;
		D3D11_TEXTURE2D_DESC desc = {};
		SceneBuffers.GIBuffer[currentIndex]->GetDesc(&desc);
""", "readback source")

s = rep(s,
"""			Context->CopyResource(GIDebugStaging, SceneBuffers.GIBuffer);
""",
"""			Context->CopyResource(GIDebugStaging, SceneBuffers.GIBuffer[currentIndex]);
""", "readback copy")

# swap and remember the camera
s = rep(s,
"""		Context->OMSetBlendState(PresentPass.BlendState, nullptr, 0xffffffff);
		ID3D11ShaderResourceView* nullsrvs[2] = { nullptr, nullptr };
		Context->PSSetShaderResources(0, 2, nullsrvs);
	}
}
""",
"""		Context->OMSetBlendState(PresentPass.BlendState, nullptr, 0xffffffff);
		ID3D11ShaderResourceView* nullsrvs[2] = { nullptr, nullptr };
		Context->PSSetShaderResources(0, 2, nullsrvs);
	}

	// What was just written becomes next frame's history, and this frame's camera becomes the one
	// history is reprojected through.
	SceneBuffers.GIBufferIndex = historyIndex;
	GIPrevWorldToView = CurrentFrame->WorldToView;
	GIPrevProjection = CurrentFrame->Projection;
	GIPrevValid = true;
}
""", "swap")

# invalidate history when the setting changes or buffers are rebuilt
s = rep(s,
"""	GIDebugPending = enabled;
""",
"""	GIDebugPending = enabled;
	GIPrevValid = false;
""", "invalidate history")
save(p, crlf, s)
print("patched")
