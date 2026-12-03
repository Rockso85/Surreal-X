#pragma once

#include "Math/vec.h"
#include "Math/mat.h"
#include "Math/coords.h"

#include "Packages/Engine/Resources/Textures/UTexture.h"

#include <surrealwidgets/core/canvas.h>
#include <surrealwidgets/core/rect.h>

class UTexture;
class UActor;
class Widget;
enum class RenderAPI;

struct SceneNode
{
	int XB, YB; // viewport top left
	int X, Y; // viewport size
	float FX, FY;
	float FX2, FY2;
	Widget* Viewport = nullptr;
	float FovAngle;

	mat4 ObjectToWorld;
	mat4 WorldToView;
	mat4 Projection;

	vec4 NearClip = vec4(0.0f, 0.0f, 1.0f, -1.0f);
	float Zoom = 1.0f;
};

struct GouraudVertex
{
	vec3 Point;
	vec3 Light;
	vec3 Normal;		// world space, used by per-pixel actor lighting
	vec2 UV;
	vec4 Fog;
};

struct SurfaceFacet
{
	Coords MapCoords;
	vec3* Vertices;
	uint32_t VertexCount;
};

struct TextureColor
{
	TextureColor() = default;
	TextureColor(uint8_t r, uint8_t g, uint8_t b, uint8_t a) : R(r), G(g), B(b), A(a) { }

	uint8_t R, G, B, A;
};

enum class TextureFormat : uint32_t;

struct TextureInfo
{
	uint64_t CacheID = 0;
	bool bRealtimeChanged = false;

	UTexture* Texture = nullptr;
	float UScale = 1.0f;
	float VScale = 1.0f;
	vec2 Pan = { 0.0f };

	// to do: give these correct values
	TextureFormat Format = {};
	int USize = 1;
	int VSize = 1;
	int NumMips = 0;
	UnrealMipmap* Mips = nullptr;
	TextureColor* Palette = nullptr;
};

inline float GetUMult(const TextureInfo& Info) { return 1.0f / (Info.UScale * Info.USize); }
inline float GetVMult(const TextureInfo& Info) { return 1.0f / (Info.VScale * Info.VSize); }

struct SurfaceInfo
{
	uint32_t PolyFlags = 0;
	TextureInfo* Texture = nullptr;
	TextureInfo* LightMap = nullptr;
	TextureInfo* MacroTexture = nullptr;
	TextureInfo* DetailTexture = nullptr;
	TextureInfo* FogMap = nullptr;

	// The zone's ambient light, for live (non-lightmapped) level shading. Zero unless a draw
	// path fills it in: a path that forgets must shade as unlit, not as whatever was on the stack.
	vec3 Ambient = vec3(0.0f);

	// Real lights reaching this surface, filled for level geometry so the renderer can
	// shade bump maps per pixel. Empty for everything else.
	enum { MaxSurfaceLights = 8 };
	int NumLights = 0;
	vec3 LightLocations[MaxSurfaceLights];
	vec3 LightColors[MaxSurfaceLights];
	float LightInvRadiusSquared[MaxSurfaceLights];
};

class OutputDevice
{
public:
	void Log(const std::string& text) { }
};

enum class StencilPolygonType
{
	Increment,
	Decrement,
	DepthClear,
};

class RenderDevice
{
public:
	static std::unique_ptr<RenderDevice> Create(Widget* viewport, RenderAPI renderAPI);

	RenderDevice();
	virtual ~RenderDevice() = default;

	virtual void Flush(bool AllowPrecache) = 0;
	virtual bool Exec(std::string Cmd, OutputDevice& Ar) { return false; }
	virtual void Lock(vec4 FlashScale, vec4 FlashFog, vec4 ScreenClear, uint8_t* HitData, int* HitSize) = 0;
	virtual void Unlock(bool Blit) = 0;
	virtual void DrawComplexSurface(SurfaceInfo& Surface, SurfaceFacet& Facet) = 0;
	virtual void DrawGouraudPolygon(TextureInfo& Info, const GouraudVertex* Pts, int NumPts, uint32_t PolyFlags) = 0;
	virtual void DrawStencilPolygon(StencilPolygonType type, const vec3* Pts, int NumPts) = 0;
	virtual void DrawTile(TextureInfo& Info, float X, float Y, float XL, float YL, float U, float V, float UL, float VL, float Z, vec4 Color, vec4 Fog, uint32_t PolyFlags) = 0;
	virtual void Draw3DLine(vec4 Color, uint32_t LineFlags, vec3 P1, vec3 P2) = 0;
	virtual void Draw2DLine(vec4 Color, uint32_t LineFlags, vec3 P1, vec3 P2) = 0;
	virtual void Draw2DPoint(vec4 Color, uint32_t LineFlags, float X1, float Y1, float X2, float Y2, float Z) = 0;
	virtual void SetStencilRef(int reference) = 0;
	virtual void ClearZ() = 0;
	virtual void PushHit(const uint8_t* Data, int Count) = 0;
	virtual void PopHit(int Count, bool bForce) = 0;
	virtual void ReadPixels(TextureColor* Pixels) = 0;
	virtual void EndFlash() = 0;
	virtual void SetSceneNode(SceneNode* Frame) = 0;
	virtual void PrecacheTexture(TextureInfo& Info, uint32_t PolyFlags) = 0;
	virtual bool SupportsTextureFormat(TextureFormat Format) = 0;
	virtual void UpdateTextureRect(TextureInfo& Info, int U, int V, int UL, int VL) = 0;

	// Lights for the actor about to be drawn, for per-pixel lighting. The renderer turns
	// these into view space itself; ClearPackLighting drops back to vertex lighting.
	virtual void SetPackLighting(const vec3& ambient, float scaleGlow, const vec3* locations, const vec3* colors, const float* invRadiusSquared, int count) { }
	virtual void ClearPackLighting() { }

	bool ParseCommand(std::string* cmd, const std::string& keyword) { return false; }

	Widget* Viewport = nullptr;
	bool PrecacheOnFlip = false;
	float Brightness = 0.5f;

	// 2D rendering
	bool IsOrtho = false;
	bool IsOrthoLowDetail = false;

	// For editor hit testing
	int HitX = 0;
	int HitY = 0;
	int HitWidth = 0;
	int HitHeight = 0;

	// Settings
	bool UseVSync = true;
	float GammaOffset = 0.0f;
	float GammaOffsetRed = 0.0f;
	float GammaOffsetGreen = 0.0f;
	float GammaOffsetBlue = 0.0f;
	uint8_t LinearBrightness = 128; // 0.0f;
	uint8_t Contrast = 128; // 1.0f;
	uint8_t Saturation = 255; // 1.0f;
	int GrayFormula = 1;
	bool Hdr = false;
	uint8_t HdrScale = 128;
	bool Bloom = false;
	uint8_t BloomAmount = 128;
	float LODBias = -0.5f;
	uint8_t AntialiasMode = 2; // 4x multisample
	uint8_t GammaMode = 0;
	uint8_t LightMode = 0;
	bool GammaCorrectScreenshots = true;
	bool UseDebugLayer = false;

	// External texture pack maps, switched from the console settings page.
	bool PackNormalMaps = true;
	bool PackHeightMaps = true;
	bool PackPerPixel = true;		// shade bump maps from the level's lights
	bool PackDynamicLighting = false;	// light level geometry live instead of from the lightmap
	bool PackShadows = true;		// sample the per-light shadow cubes in live lighting
	virtual void SetGlobalIlluminationEnabled(bool enabled) {}	// may rebuild scene buffers

	// A coarse volume of light baked at level load in world space, RGBA8: rgb is the light
	// arriving at the point, a is how open it is. Null data clears it.
	virtual void SetIrradianceGrid(const vec3& gridMin, const vec3& gridExtent, int dimX, int dimY, int dimZ, const uint8_t* rgba) {}
	bool PackGI = false;			// screen-space global illumination over the baked scene
	float GIStrength = 0.5f;
	float GIAOStrength = 0.0f;	// how far the baked and screen space occlusion darken the image
	bool GILogged = false;

	// Shadows for live lighting. The engine hands over each light and the level polygons around
	// it; the device renders that light's depth cube once, and again when the light moves.
	// index < 0 adds a new light, index >= 0 re-bakes an existing one in place.
	virtual int BeginShadowLight(const vec3& location, float radius, int index = -1) { return -1; }
	virtual void AddShadowCaster(const vec3* points, int count) { }
	virtual void EndShadowLight() { }
	virtual void ClearShadowLights() { }
	virtual int ShadowLightTotal() const { return 0; }
	float PackRelief = 0.5f;		// 0..1, scales the parallax depth
	bool PackTessellation = false;
	// Tessellation is implemented (hull/domain shaders in Scene.tesc/tese) but the console row is
	// gone: on hardware the patch draws produced nothing and the level's walls disappeared. Kept
	// permanently off until there is a way to see the result while working on it.
	// CPU subdivision of level geometry is implemented (DrawSubdividedSurfaceFaces, with the
	// height decoded from the pack's own mip) but the console row is gone: on hardware the pack's
	// height maps pushed vertices around by shading data, so walls swelled unevenly and some bent
	// inward. Kept permanently off; see docs/NOTES.md before reviving it.
	bool PackSubdivision = false;
	int PackSubdivisionBudget = 65536;			// vertices per frame, unused while the flag is off
	float PackSubdivisionDistance = 1500.0f;	// world units, unused while the flag is off
};

class RenderDeviceTexture : public CanvasTexture
{
public:
	TextureInfo Info;
	UnrealMipmap Mip;
};

class RenderDeviceCanvas : public Canvas
{
public:
	RenderDeviceCanvas(RenderDevice* device);

	void begin(const Colorf& color) override;
	void end() override;

	void begin3d() override;
	void end3d() override;

	RenderDevice* GetRenderDevice() { return device; }

protected:
	std::unique_ptr<CanvasTexture> createTexture(int width, int height, const void* pixels, ImageFormat format) override;
	void drawLineAntialiased(float x0, float y0, float x1, float y1, Colorf color) override;
	void fillTile(float x, float y, float width, float height, Colorf color) override;
	void drawTile(CanvasTexture* texture, float x, float y, float width, float height, float u, float v, float uvwidth, float uvheight, Colorf color) override;
	void drawGlyph(CanvasTexture* texture, float x, float y, float width, float height, float u, float v, float uvwidth, float uvheight, Colorf color) override;

private:
	RenderDevice* device = nullptr;
	SceneNode frame;
};
