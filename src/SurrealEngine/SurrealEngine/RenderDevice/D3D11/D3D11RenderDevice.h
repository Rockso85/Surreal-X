#pragma once

#include "RenderDevice/RenderDevice.h"
#include "Packages/Engine/Resources/Level/UModel.h"
#include "Packages/Engine/Resources/Textures/UTexture.h"

#include "Math/vec.h"
#include "Math/mat.h"
#include "Utils/ComPtr.h"
#include <set>
#include <string>

#include "D3D11TextureManager.h"
#include "D3D11UploadManager.h"
#include "D3D11CachedTexture.h"

#include <D3D11.h>
#include <dxgi1_2.h>
#include <dxgi1_4.h>
#include <d3dcompiler.h>
#include <dxgi1_5.h>

struct D3D11SceneVertex
{
	uint32_t Flags;
	vec3 Position;
	vec2 TexCoord;
	vec2 TexCoord2;
	vec2 TexCoord3;
	vec2 TexCoord4;
	vec4 Color;
	vec3 Normal;
};

struct D3D11ScenePushConstants
{
	mat4 ObjectToProjection;
	mat4 ObjectToView;
	vec4 NearClip;
	int HitIndex;
	int Padding1, Padding2, Padding3;
};

struct D3D11PackLightBlock
{
	vec4 Params;		// x = lights, y = mode, z = relief scale, w = per-pixel lighting
	vec4 Ambient;		// rgb = ambient colour, a = scale glow (actor lighting)
	vec4 Position[8];	// xyz = light position in view space, w = 1 / radius^2
	vec4 Color[8];
	vec4 Shadow[8];		// x = first shadow map slice of this light, negative when it casts none
	vec4 ShadowWorld[8];	// xyz = light position in world space, w = radius: the shadow lookup
				// happens in world space, where the cubes were baked
	vec4 UvBounds;		// xy = min diffuse UV of the surface, zw = max (tessellation edge fade)
	vec4 Tess;			// x = tessellate this batch, y = max factor, z = height in world units, w = fade distance
};

	// The per-surface texture mapping that turns a world position into every texture coordinate
// the scene shader wants. Shared by the plain polygon path and the subdivided one.
struct SurfaceVertexMapping
{
	vec3 XAxis, YAxis;
	float UPan = 0.0f, VPan = 0.0f, UMult = 0.0f, VMult = 0.0f;
	float LMUPan = 0.0f, LMVPan = 0.0f, LMUMult = 0.0f, LMVMult = 0.0f;
	float MacroUPan = 0.0f, MacroVPan = 0.0f, MacroUMult = 0.0f, MacroVMult = 0.0f;
	float DetailUPan = 0.0f, DetailVPan = 0.0f, DetailUMult = 0.0f, DetailVMult = 0.0f;
};

struct D3D11PresentPushConstants
{
	float Contrast;
	float Saturation;
	float Brightness;
	float HdrScale;
	vec4 GammaCorrection;
};

struct D3D11BloomPushConstants
{
	float SampleWeights[8];
};

struct D3D11GIPushConstants
{
	mat4 ViewToClip;
	vec4 ProjParams;	// x = near, y = far, z = tan(fov/2), w = aspect
	vec4 GIParams;		// x = strength, y = radius in view units, z = steps, w = frame counter
	vec4 Screen;		// xy = gi buffer size, zw = scene size
	mat4 CameraToWorld;
	mat4 WorldToViewPrev;
	mat4 ProjectionPrev;
	vec4 HistoryParams;	// x = history valid, y = how much of it to keep
	vec4 GridMin;		// xyz = world min of the volume, w = 1 when it exists
	vec4 GridExtent;	// xyz = world extent, w = ambient occlusion strength
	vec4 GridDims;		// xyz = resolution
};

class D3D11RenderDevice : public RenderDevice
{
public:
	D3D11RenderDevice(Widget* viewport);

	// UWP: the shell owns the window, so there is no HWND to hand DXGI. When a
	// CoreWindow is registered here the device creates its swap chain with
	// CreateSwapChainForCoreWindow instead of CreateSwapChainForHwnd, and skips
	// MakeWindowAssociation (an HWND-only API). Pass nullptr to go back to Win32.
	static void SetUwpCoreWindow(IUnknown* coreWindow);
	~D3D11RenderDevice();

	// To do: port this
	bool Init(int NewX, int NewY, bool Fullscreen);
	bool SetRes(int NewX, int NewY, bool Fullscreen);
	void Exit();

	void Flush(bool AllowPrecache) override;
	void Lock(vec4 FlashScale, vec4 FlashFog, vec4 ScreenClear, uint8_t* HitData, int* HitSize) override;
	void Unlock(bool Blit) override;
	void DrawComplexSurface(SurfaceInfo& Surface, SurfaceFacet& Facet) override;
	void DrawGouraudPolygon(TextureInfo& Info, const GouraudVertex* Pts, int NumPts, uint32_t PolyFlags) override;
	void DrawStencilPolygon(StencilPolygonType type, const vec3* Pts, int NumPts) override;
	void DrawTile(TextureInfo& Info, float X, float Y, float XL, float YL, float U, float V, float UL, float VL, float Z, vec4 Color, vec4 Fog, uint32_t PolyFlags) override;
	void Draw3DLine(vec4 Color, uint32_t LineFlags, vec3 OrigP, vec3 OrigQ) override;
	void Draw2DLine(vec4 Color, uint32_t LineFlags, vec3 P1, vec3 P2) override;
	void Draw2DPoint(vec4 Color, uint32_t LineFlags, float X1, float Y1, float X2, float Y2, float Z) override;
	void SetStencilRef(int reference) override;
	void ClearZ() override;
	void PushHit(const uint8_t* Data, int Count) override;
	void PopHit(int Count, bool bForce) override;
	void ReadPixels(TextureColor* Pixels) override;
	void EndFlash() override;
	void SetSceneNode(SceneNode* Frame) override;
	void PrecacheTexture(TextureInfo& Info, uint32_t PolyFlags) override;
	bool SupportsTextureFormat(TextureFormat Format) override;
	void UpdateTextureRect(TextureInfo& Info, int U, int V, int UL, int VL) override;
	void SetPackLighting(const vec3& ambient, float scaleGlow, const vec3* locations, const vec3* colors, const float* invRadiusSquared, int count) override;
	void ClearPackLighting() override;

	void SetHitLocation();

	void SetDebugName(ID3D11Device* obj, const char* name);
	void SetDebugName(ID3D11DeviceChild* obj, const char* name);

	HWND WindowHandle = 0;
	ComPtr<ID3D11Device> Device;
	D3D_FEATURE_LEVEL FeatureLevel = {};
	ComPtr<ID3D11DeviceContext> Context;
	ComPtr<IDXGISwapChain> SwapChain;
	ComPtr<IDXGISwapChain1> SwapChain1;
	ComPtr<ID3D11Debug> DebugLayer;
	ComPtr<ID3D11InfoQueue> InfoQueue;
	ComPtr<ID3D11Texture2D> BackBuffer;
	ComPtr<ID3D11RenderTargetView> BackBufferView;
	bool DxgiSwapChainAllowTearing = false;
	int BufferCount = 2;
	std::set<std::string> SeenDebugMessages;
	int TotalSeenDebugMessages = 0;

	struct PPBlurLevel
	{
		ComPtr<ID3D11Texture2D> VTexture;
		ComPtr<ID3D11RenderTargetView> VTextureRTV;
		ComPtr<ID3D11ShaderResourceView> VTextureSRV;
		ComPtr<ID3D11Texture2D> HTexture;
		ComPtr<ID3D11RenderTargetView> HTextureRTV;
		ComPtr<ID3D11ShaderResourceView> HTextureSRV;
		int Width = 0;
		int Height = 0;
	};

	struct
	{
		ComPtr<ID3D11Texture2D> ColorBuffer;
		ComPtr<ID3D11Texture2D> HitBuffer;
		ComPtr<ID3D11Texture2D> DepthBuffer;
		ComPtr<ID3D11Texture2D> PPImage[2];
		ComPtr<ID3D11Texture2D> PPHitBuffer;
		ComPtr<ID3D11Texture2D> StagingHitBuffer;
		ComPtr<ID3D11RenderTargetView> ColorBufferView;
		ComPtr<ID3D11RenderTargetView> HitBufferView;
		ComPtr<ID3D11DepthStencilView> DepthBufferView;
		ComPtr<ID3D11RenderTargetView> PPHitBufferView;
		ComPtr<ID3D11RenderTargetView> PPImageView[2];
		ComPtr<ID3D11ShaderResourceView> HitBufferShaderView;

		// Screen-space global illumination: half resolution ray march, added over the scene.
		// Two of them: last frame's result is reprojected and reused as history, which is what
		// stops the term from being rebuilt out of only what this frame happens to see.
		ComPtr<ID3D11Texture2D> GIBuffer[2];
		ComPtr<ID3D11RenderTargetView> GIBufferView[2];
		ComPtr<ID3D11ShaderResourceView> GIBufferShaderView[2];
		int GIBufferIndex = 0;
		ComPtr<ID3D11ShaderResourceView> DepthShaderView;
		// View space surface normal of the scene pass, so the GI gather does not have to guess one
		// from depth derivatives. Only bound while global illumination is on.
		ComPtr<ID3D11Texture2D> NormalBuffer;
		ComPtr<ID3D11RenderTargetView> NormalBufferView;
		ComPtr<ID3D11ShaderResourceView> NormalShaderView;
		int GIBufferSizeX = 0;
		int GIBufferSizeY = 0;
		ComPtr<ID3D11ShaderResourceView> PPImageShaderView[2];
		enum { NumBloomLevels = 4 };
		PPBlurLevel BlurLevels[NumBloomLevels];
		int Width = 0;
		int Height = 0;
		int Multisample = 0;
	} SceneBuffers;

	struct ScenePipelineState
	{
		D3D11_PRIMITIVE_TOPOLOGY PrimitiveTopology = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
		ID3D11PixelShader* PixelShader = nullptr;
		ID3D11RasterizerState* RasterizerState[2] = { nullptr, nullptr };
		ComPtr<ID3D11BlendState> BlendState;
		ComPtr<ID3D11DepthStencilState> DepthStencilState;
		float MinDepth = 0.1f;
		float MaxDepth = 1.0f;
	};

	struct
	{
		ComPtr<ID3D11VertexShader> VertexShader;
		ComPtr<ID3D11InputLayout> InputLayout;
		ComPtr<ID3D11Buffer> VertexBuffer;
		ComPtr<ID3D11Buffer> IndexBuffer;
		ComPtr<ID3D11Buffer> ConstantBuffer;
		ComPtr<ID3D11Buffer> PackLightBuffer;
		ComPtr<ID3D11RasterizerState> RasterizerState[4];
		ComPtr<ID3D11PixelShader> PixelShader;
		ComPtr<ID3D11PixelShader> PixelShaderAlphaTest;
		ComPtr<ID3D11PixelShader> PixelShaderDepthClear;
		ComPtr<ID3D11HullShader> HullShader;
		ComPtr<ID3D11DomainShader> DomainShader;
		ComPtr<ID3D11SamplerState> Samplers[16];
		ScenePipelineState Pipelines[33];
		ScenePipelineState TilePipelines[33];
		ScenePipelineState LinePipeline[2];
		ScenePipelineState PointPipeline[2];
		ScenePipelineState StencilPipelines[3];
		float LODBias = 0.0f;
	} ScenePass;

	static const int D3D11SceneVertexBufferSize = 16 * 1024;
	static const int SceneIndexBufferSize = 32 * 1024;

	struct DrawBatchEntry
	{
		size_t SceneIndexStart = 0;
		size_t SceneIndexEnd = 0;
		ScenePipelineState* Pipeline = nullptr;
		D3D11CachedTexture* Tex = nullptr;
		D3D11CachedTexture* Lightmap = nullptr;
		D3D11CachedTexture* Detailtex = nullptr;
		D3D11CachedTexture* Macrotex = nullptr;
		D3D11CachedTexture* Bumpmap = nullptr;
		D3D11CachedTexture* Heightmap = nullptr;
		D3D11PackLightBlock PackLights;
		uint32_t TexSamplerMode = 0;
		uint32_t DetailtexSamplerMode = 0;
		uint32_t MacrotexSamplerMode = 0;
		float BlendConstants[4] = {};
	} Batch;
	std::vector<DrawBatchEntry> QueuedBatches;
	bool ActorLightsValid = false;
	bool TessellationLogged = false;
	// CPU geometry relief, per frame: how many vertices it generated, on how many surfaces,
	// and how many surfaces fell back to their plain polygon.
	bool SubdivisionLogged = false;
	bool SubdivisionUnsupportedLogged = false;
	int SubdivisionVertices = 0;
	int SubdivisionSurfaces = 0;
	int SubdivisionSkipped = 0;
	D3D11PackLightBlock ActorPackLights;
	D3D11CachedTexture* nulltex = nullptr;

	D3D11SceneVertex* SceneVertices = nullptr;
	size_t D3D11SceneVertexPos = 0;

	uint32_t* SceneIndexes = nullptr;
	size_t SceneIndexPos = 0;

	struct
	{
		ComPtr<ID3D11VertexShader> PPStep;
		ComPtr<ID3D11InputLayout> PPStepLayout;
		ComPtr<ID3D11Buffer> PPStepVertexBuffer;
		ComPtr<ID3D11PixelShader> HitResolve;
		ComPtr<ID3D11PixelShader> Present[16];
		ComPtr<ID3D11Buffer> PresentConstantBuffer;
		ComPtr<ID3D11Texture2D> DitherTexture;
		ComPtr<ID3D11ShaderResourceView> DitherTextureView;
		ComPtr<ID3D11BlendState> BlendState;
		ComPtr<ID3D11DepthStencilState> DepthStencilState;
		ComPtr<ID3D11RasterizerState> RasterizerState;
	} PresentPass;

	struct
	{
		ComPtr<ID3D11PixelShader> Extract;
		ComPtr<ID3D11PixelShader> Combine;
		ComPtr<ID3D11PixelShader> BlurVertical;
		ComPtr<ID3D11PixelShader> BlurHorizontal;
		ComPtr<ID3D11Buffer> ConstantBuffer;
		ComPtr<ID3D11BlendState> AdditiveBlendState;

	} BloomPass;

	struct D3D11GIPass
	{
		ComPtr<ID3D11PixelShader> GIMarch;
		ComPtr<ID3D11PixelShader> GIMarchMS;
		ComPtr<ID3D11PixelShader> GIComposite;
		ComPtr<ID3D11PixelShader> GIDenoiseH;
		ComPtr<ID3D11PixelShader> GIDenoiseV;
		ComPtr<ID3D11PixelShader> GIAO;
		ComPtr<ID3D11Buffer> GIConstantBuffer;
	} GIPass;

	ComPtr<ID3D11Texture3D> IrradianceVolume;
	ComPtr<ID3D11ShaderResourceView> IrradianceVolumeView;
	ComPtr<ID3D11BlendState> GIAOBlendState;
	vec3 IrradianceMin;
	vec3 IrradianceExtent;
	int IrradianceDims[3] = { 0, 0, 0 };

	std::unique_ptr<D3D11TextureManager> Textures;
	std::unique_ptr<D3D11UploadManager> Uploads;

	int RefreshRate = 0;

	struct
	{
		int ComplexSurfaces = 0;
		int GouraudPolygons = 0;
		int StencilPolygons = 0;
		int Tiles = 0;
		int DrawCalls = 0;
		int Uploads = 0;
		int RectUploads = 0;
		int BuffersUsed = 0;
	} Stats;

private:
	struct ComplexSurfaceInfo
	{
		SurfaceFacet* facet;
		D3D11CachedTexture* tex;
		D3D11CachedTexture* lightmap;
		D3D11CachedTexture* macrotex;
		D3D11CachedTexture* detailtex;
		D3D11CachedTexture* fogmap;
		D3D11CachedTexture* bumpmap;
		D3D11CachedTexture* heightmap;
		UTexture* heighttex = nullptr;	// the pack height map's decoded mip, for CPU subdivision
		D3D11PackLightBlock packlights;
		vec4* editorcolor;
	};
	void DrawComplexSurfaceFaces(const ComplexSurfaceInfo& info);
	bool DrawSubdividedSurfaceFaces(const ComplexSurfaceInfo& info, const SurfaceVertexMapping& mapping, uint32_t flags, const vec4& color);
	D3D11CachedTexture* GetPackTexture(TextureInfo* base, bool bump);

	void ReleaseSwapChainResources();
	bool UpdateSwapChain();
	void SetColorSpace();
	void ResizeSceneBuffers(int width, int height, int multisample);
	void ClearTextureCache();

	void CreatePresentPass();
	void CreateBloomPass();
	void CreateGIPass();
	void SetGlobalIlluminationEnabled(bool enabled);
	void SetIrradianceGrid(const vec3& gridMin, const vec3& gridExtent, int dimX, int dimY, int dimZ, const uint8_t* rgba) override;
	void RunGIPass();
	void CreateScenePass();
	void ReleaseScenePass();
	void ReleaseBloomPass();
	void ReleasePresentPass();

	void CreateSceneSamplers();
	void ReleaseSceneSamplers();
	void UpdateLODBias();

	void ReleaseSceneBuffers();

	void RunBloomPass();
	void BlurStep(ID3D11ShaderResourceView* input, ID3D11RenderTargetView* output, bool vertical);
	float ComputeBlurGaussian(float n, float theta);
	void ComputeBlurSamples(int sampleCount, float blurAmount, float* sampleWeights);

	void SetPipeline(ScenePipelineState* pipeline);
	void SetPipeline(uint32_t polyflags, bool tile);
	void SetDescriptorSet(uint32_t polyflags, D3D11CachedTexture* tex = nullptr, bool clamp = false);
	void SetDescriptorSet(uint32_t polyflags, const ComplexSurfaceInfo& info);

	void AddDrawBatch();
	void DrawBatches(bool nextBuffer = false);
	void DrawEntry(const DrawBatchEntry& entry);

	void PrintDebugLayerMessages();

	HWND GetWindowHandle();

	struct VertexReserveInfo
	{
		D3D11SceneVertex* vptr;
		uint32_t* iptr;
		uint32_t vpos;
	};

	VertexReserveInfo ReserveVertices(size_t vcount, size_t icount)
	{
		if (!SceneVertices || !SceneIndexes)
			return { nullptr, nullptr, 0 };

		// If buffers are full, flush and wait for room.
		if (D3D11SceneVertexPos + vcount > (size_t)D3D11SceneVertexBufferSize || SceneIndexPos + icount > (size_t)SceneIndexBufferSize)
		{
			// If the request is larger than our buffers we can't draw this.
			if (vcount > (size_t)D3D11SceneVertexBufferSize || icount > (size_t)SceneIndexBufferSize)
				return { nullptr, nullptr, 0 };

			DrawBatches(true);
		}

		return { SceneVertices + D3D11SceneVertexPos, SceneIndexes + SceneIndexPos, (uint32_t)D3D11SceneVertexPos };
	}

	void UseVertices(size_t vcount, size_t icount)
	{
		D3D11SceneVertexPos += vcount;
		SceneIndexPos += icount;
	}

	int GetSettingsMultisample();

	ScenePipelineState* GetPipeline(uint32_t PolyFlags, bool tile);

	void CreateVertexShader(ComPtr<ID3D11VertexShader>& outShader, const std::string& shaderName, ComPtr<ID3D11InputLayout>& outInputLayout, const std::string& inputLayoutName, const std::vector<D3D11_INPUT_ELEMENT_DESC>& elements, const std::string& filename, const std::vector<std::string> defines = {});
	void CreateTessellationShaders();
	void ClearTessellationStages();
	void CreatePixelShader(ComPtr<ID3D11PixelShader>& outShader, const std::string& shaderName, const std::string& filename, const std::vector<std::string> defines = {});
	std::vector<uint8_t> CompileHlsl(const std::string& filename, const std::string& shadertype, const std::vector<std::string> defines = {});

	vec4 ApplyInverseGamma(vec4 color);

	D3D11PresentPushConstants GetD3D11PresentPushConstants();

	bool VerticesMapped() const { return SceneVertices && SceneIndexes; }
	void MapVertices(bool nextBuffer);
	void UnmapVertices();

	bool UsePrecache = true;
	vec4 FlashScale = vec4(0.0f);
	vec4 FlashFog = vec4(0.0f);
	SceneNode* CurrentFrame = nullptr;
	float Aspect = 0.0f;
	int GIFrameCounter = 0;
	mat4 GIPrevWorldToView = mat4::identity();
	mat4 GIPrevProjection = mat4::identity();
	bool GIPrevValid = false;
	// A silent gather and a dim one look the same on screen, so the first frame after enabling
	// reads the half resolution buffer back and reports what is actually in it.
	bool GIDebugPending = true;
	// Eight consecutive frames are read back, not one: a term that flickers and a term that is
	// steady look identical in a single sample.
	int GIDebugRemaining = 0;
	ComPtr<ID3D11Texture2D> GIDebugStaging;
	ComPtr<ID3D11Texture2D> GIDebugNormalStaging;
	uint8_t SavedAntialiasMode = 2;
	float RProjZ = 0.0f;
	float RFX2 = 0.0f;
	float RFY2 = 0.0f;
	D3D11ScenePushConstants SceneConstants = {};
	D3D11_VIEWPORT SceneViewport = {};
	bool DepthCuedActive = false;

	struct HitQuery
	{
		int Start = 0;
		int Count = 0;
	};

	uint8_t* HitData = nullptr;
	int* HitSize = nullptr;
	std::vector<uint8_t> HitQueryStack;
	std::vector<HitQuery> HitQueries;
	std::vector<uint8_t> HitBuffer;

	int ForceHitIndex = -1;
	HitQuery ForceHit;

	bool IsLocked = false;
	bool ActiveHdr = false;

	struct
	{
		int Width = 0;
		int Height = 0;
	} DesktopResolution;

	bool CurrentFullscreen = 0;
	int CurrentSizeX = 0;
	int CurrentSizeY = 0;

	int StencilRef = 0;
	// Depth cubes for live lighting shadows: six faces per light in one array texture. The bake
	// and the shader select the face the same way (dominant axis, then the basis table), so they
	// cannot disagree about which tile a direction lands in.
	struct D3D11ShadowConstants
	{
		vec4 Face;		// xyz = face direction, w = near plane
		vec4 Right;		// xyz = face right axis, w = far plane
		vec4 Up;		// xyz = face up axis
		vec4 Origin;	// xyz = light position
	};

	static const int MaxShadowLights = 32;
	static const int ShadowFaceSize = 192;	// SHADOW_FACE_SIZE in Scene.frag must match

	vec3 ShadowLightLocations[MaxShadowLights] = {};
	float ShadowLightRadii[MaxShadowLights] = {};
	bool ShadowLightValid[MaxShadowLights] = {};
	int ShadowLightCount = 0;
	bool ShadowDiagnosticDone = false;
	unsigned long long ShadowSlicesAssigned = 0;
	int ShadowLightBeingBaked = -1;
	std::vector<vec3> ShadowCasterPoints;

	ComPtr<ID3D11Texture2D> ShadowAtlas;
	ComPtr<ID3D11ShaderResourceView> ShadowAtlasView;
	ComPtr<ID3D11DepthStencilView> ShadowFaceViews[MaxShadowLights * 6];
	ComPtr<ID3D11SamplerState> ShadowSampler;
	ComPtr<ID3D11VertexShader> ShadowVertexShader;
	ComPtr<ID3D11InputLayout> ShadowInputLayout;
	ComPtr<ID3D11Buffer> ShadowConstantBuffer;
	ComPtr<ID3D11Buffer> ShadowVertexBuffer;
	UINT ShadowVertexBufferSize = 0;
	ComPtr<ID3D11DepthStencilState> ShadowDepthState;
	ComPtr<ID3D11RasterizerState> ShadowRasterState;

	void CreateShadowResources();
	void RenderShadowFaces(int index, const vec3& location, float radius);
	int FindShadowLight(const vec3& location) const;

public:
	int BeginShadowLight(const vec3& location, float radius, int index = -1) override;
	void AddShadowCaster(const vec3* points, int count) override;
	void EndShadowLight() override;
	void ClearShadowLights() override;
	int ShadowLightTotal() const override { return ShadowLightCount; }

private:

};

inline void ThrowIfFailed(HRESULT result, const char* msg) { if (FAILED(result)) throw std::runtime_error(msg); }

inline void D3D11RenderDevice::SetPipeline(ScenePipelineState* pipeline)
{
	if (pipeline != Batch.Pipeline)
	{
		AddDrawBatch();
		Batch.Pipeline = pipeline;
	}
}

inline void D3D11RenderDevice::SetPipeline(uint32_t PolyFlags, bool tile)
{
	auto pipeline = GetPipeline(PolyFlags, tile);
	if (pipeline != Batch.Pipeline)
	{
		AddDrawBatch();
		Batch.Pipeline = pipeline;
	}
}

inline void D3D11RenderDevice::SetDescriptorSet(uint32_t PolyFlags, D3D11CachedTexture* tex, bool clamp)
{
	if (!tex) tex = nulltex;

	uint32_t samplermode = 0;
	if (PolyFlags & PF_NoSmooth) samplermode |= 1;
	if (clamp) samplermode |= 2;
	samplermode |= (tex->DummyMipmapCount << 2);

	if (Batch.Tex != tex || Batch.TexSamplerMode != samplermode || Batch.Lightmap != nulltex || Batch.Detailtex != nulltex || Batch.DetailtexSamplerMode != 0 || Batch.Macrotex != nulltex || Batch.MacrotexSamplerMode != 0)
	{
		AddDrawBatch();
		Batch.Tex = tex;
		Batch.Lightmap = nulltex;
		Batch.Detailtex = nulltex;
		Batch.Macrotex = nulltex;
		Batch.TexSamplerMode = samplermode;
		Batch.DetailtexSamplerMode = 0;
		Batch.MacrotexSamplerMode = 0;
		Batch.Bumpmap = nullptr;
		Batch.Heightmap = nullptr;
		Batch.PackLights = D3D11PackLightBlock();
	}
}

inline void D3D11RenderDevice::SetDescriptorSet(uint32_t PolyFlags, const ComplexSurfaceInfo& info)
{
	uint32_t samplermode = 0;
	if (PolyFlags & PF_NoSmooth) samplermode |= 1;
	samplermode |= (info.tex->DummyMipmapCount << 2);

	int detailsamplermode = info.detailtex->DummyMipmapCount << 2;
	int macrosamplermode = info.macrotex->DummyMipmapCount << 2;

	if (Batch.Tex != info.tex || Batch.TexSamplerMode != samplermode || Batch.Lightmap != info.lightmap || Batch.Detailtex != info.detailtex || Batch.DetailtexSamplerMode != detailsamplermode || Batch.Macrotex != info.macrotex || Batch.MacrotexSamplerMode != macrosamplermode || Batch.Bumpmap != info.bumpmap || Batch.Heightmap != info.heightmap || memcmp(&Batch.PackLights, &info.packlights, sizeof(D3D11PackLightBlock)) != 0)
	{
		AddDrawBatch();
		Batch.Tex = info.tex;
		Batch.Lightmap = info.lightmap;
		Batch.Detailtex = info.detailtex;
		Batch.Macrotex = info.macrotex;
		Batch.Bumpmap = info.bumpmap;
		Batch.Heightmap = info.heightmap;
		Batch.PackLights = info.packlights;
		Batch.TexSamplerMode = samplermode;
		Batch.DetailtexSamplerMode = detailsamplermode;
		Batch.MacrotexSamplerMode = macrosamplermode;
	}
}
