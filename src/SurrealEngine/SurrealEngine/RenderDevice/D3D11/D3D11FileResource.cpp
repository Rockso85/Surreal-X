
#include "Precomp.h"
#include "D3D11FileResource.h"

// I probably should find a less brain dead way of doing this. :)

std::string D3D11FileResource::readAllText(const std::string& filename)
{
	if (filename == "shaders/Shadow.vert")
	{
		return R"(
			cbuffer ShadowParams : register(b0)
			{
				float4 ShadowFace;		// xyz = face direction, w = near plane
				float4 ShadowRight;		// xyz = face right axis, w = far plane
				float4 ShadowUp;		// xyz = face up axis
				float4 ShadowOrigin;	// xyz = light position
			};

			struct Output
			{
				float4 pos : SV_Position;
			};

			Output main(float3 position : POSITION)
			{
				// Depth seen from one of the light's six 90 degree faces. Scene.frag rebuilds exactly
				// these numbers from the direction to the light, so bake and lookup agree.
				float3 toPoint = position - ShadowOrigin.xyz;
				float axis = max(dot(toPoint, ShadowFace.xyz), 0.0001);
				float x = dot(toPoint, ShadowRight.xyz);
				float y = dot(toPoint, ShadowUp.xyz);
				float nearZ = ShadowFace.w;
				float farZ = ShadowRight.w;

				Output output;
				output.pos = float4(x, y, axis - nearZ, max(farZ - nearZ, 0.0001));
				return output;
			}
		)";
	}

	if (filename == "shaders/Scene.vert")
	{
		return R"(
			struct Input
			{
				uint Flags : AttrFlags;
				float3 Position : AttrPos;
				float2 TexCoord : AttrTexCoordOne;
				float2 TexCoord2 : AttrTexCoordTwo;
				float2 TexCoord3 : AttrTexCoordThree;
				float2 TexCoord4 : AttrTexCoordFour;
				float4 Color : AttrColor;
				float3 Normal : AttrNormal;
			};

			struct Output
			{
				float4 pos : SV_Position;
				uint flags : PixelFlags;
				float2 texCoord : PixelTexCoordOne;
				float2 texCoord2 : PixelTexCoordTwo;
				float2 texCoord3 : PixelTexCoordThree;
				float2 texCoord4 : PixelTexCoordFour;
				float4 color : PixelColor;
				float3 viewPos : PixelViewPos;
				float3 viewNormal : PixelViewNormal;
				float3 objPos : PixelObjPos;
				uint hitIndex : PixelHitIndex;
				float nearClipDistance : SV_ClipDistance0;
			};

			cbuffer Uniforms
			{
				float4x4 ObjectToProjection;
				float4x4 ObjectToView;
				float4 NearClip;
				uint HitIndex;
				uint Padding1, Padding2, Padding3;
			}

			Output main(Input input)
			{
				Output output;
				output.pos = mul(ObjectToProjection, float4(input.Position, 1.0));
				output.viewPos = mul(ObjectToView, float4(input.Position, 1.0)).xyz;
				output.viewNormal = mul((float3x3)ObjectToView, input.Normal);
				output.objPos = input.Position;
				output.nearClipDistance = dot(NearClip, mul(ObjectToView, float4(input.Position, 1.0)));
				output.flags = input.Flags;
				output.texCoord = input.TexCoord;
				output.texCoord2 = input.TexCoord2;
				output.texCoord3 = input.TexCoord3;
				output.texCoord4 = input.TexCoord4;
				output.color = input.Color;
				output.hitIndex = HitIndex;
				return output;
			}
		)";
	}
		else if (filename == "shaders/Scene.tesc")
		{
			return R"(
				struct VSOutput
				{
					float4 pos : SV_Position;
					uint flags : PixelFlags;
					float2 texCoord : PixelTexCoordOne;
					float2 texCoord2 : PixelTexCoordTwo;
					float2 texCoord3 : PixelTexCoordThree;
					float2 texCoord4 : PixelTexCoordFour;
					float4 color : PixelColor;
					float3 viewPos : PixelViewPos;
					float3 viewNormal : PixelViewNormal;
					float3 objPos : PixelObjPos;
					uint hitIndex : PixelHitIndex;
					float nearClipDistance : SV_ClipDistance0;
				};

				cbuffer PackLights : register(b1)
				{
					float4 PackParams;
					float4 PackAmbient;
					float4 PackLightPos[8];
					float4 PackLightColor[8];
					float4 PackShadow[8];
					float4 PackShadowWorld[8];
					float4 UvBounds;
					float4 TessParams;
				}

				struct PatchData
				{
					float edges[3] : SV_TessFactor;
					float inside : SV_InsideTessFactor;
				};

				// Edge length in pixels at 1080p; the real viewport size only scales the number and
				// the result is clamped.
				float EdgePixels(float4 a, float4 b)
				{
					float2 sa = a.xy / max(a.w, 1e-4) * float2(960.0, 540.0);
					float2 sb = b.xy / max(b.w, 1e-4) * float2(960.0, 540.0);
					return length(sa - sb);
				}

				PatchData PatchConstants(InputPatch<VSOutput, 3> input)
				{
					float maxTess = max(TessParams.y, 1.0);
					float furthest = max(input[0].pos.w, max(input[1].pos.w, input[2].pos.w));
					// Far surfaces stay a single patch: the relief is invisible there and the
					// triangles would only cost.
					float nearFade = saturate(1.0 - (furthest - TessParams.w * 0.5) / max(TessParams.w, 1.0));

					PatchData result;
					result.edges[0] = max(clamp(EdgePixels(input[1].pos, input[2].pos) / 24.0, 1.0, maxTess) * nearFade, 1.0);
					result.edges[1] = max(clamp(EdgePixels(input[2].pos, input[0].pos) / 24.0, 1.0, maxTess) * nearFade, 1.0);
					result.edges[2] = max(clamp(EdgePixels(input[0].pos, input[1].pos) / 24.0, 1.0, maxTess) * nearFade, 1.0);
					result.inside = max(result.edges[0], max(result.edges[1], result.edges[2]));
					return result;
				}

				[domain("tri")]
				[partitioning("fractional_odd")]
				[outputtopology("triangle_cw")]
				[outputcontrolpoints(3)]
				[patchconstantfunc("PatchConstants")]
				[maxtessfactor(8.0)]
				VSOutput main(InputPatch<VSOutput, 3> input, uint id : SV_OutputControlPointID)
				{
					return input[id];
				}
			)";
		}
		else if (filename == "shaders/Scene.tese")
		{
			return R"(
				struct VSOutput
				{
					float4 pos : SV_Position;
					uint flags : PixelFlags;
					float2 texCoord : PixelTexCoordOne;
					float2 texCoord2 : PixelTexCoordTwo;
					float2 texCoord3 : PixelTexCoordThree;
					float2 texCoord4 : PixelTexCoordFour;
					float4 color : PixelColor;
					float3 viewPos : PixelViewPos;
					float3 viewNormal : PixelViewNormal;
					float3 objPos : PixelObjPos;
					uint hitIndex : PixelHitIndex;
					float nearClipDistance : SV_ClipDistance0;
				};

				cbuffer Uniforms
				{
					float4x4 ObjectToProjection;
					float4x4 ObjectToView;
					float4 NearClip;
					uint HitIndex;
					uint Padding1, Padding2, Padding3;
				}

				cbuffer PackLights : register(b1)
				{
					float4 PackParams;
					float4 PackAmbient;
					float4 PackLightPos[8];
					float4 PackLightColor[8];
					float4 PackShadow[8];
					float4 PackShadowWorld[8];
					float4 UvBounds;
					float4 TessParams;
				}

				SamplerState samplerTexHeight : register(s5);
				Texture2D texHeight : register(t5);

				struct PatchData
				{
					float edges[3] : SV_TessFactor;
					float inside : SV_InsideTessFactor;
				};

				[domain("tri")]
				VSOutput main(PatchData data, float3 bary : SV_DomainLocation, const OutputPatch<VSOutput, 3> patch)
				{
					VSOutput output;
					output.pos = patch[0].pos * bary.x + patch[1].pos * bary.y + patch[2].pos * bary.z;
					output.flags = patch[0].flags;
					output.texCoord = patch[0].texCoord * bary.x + patch[1].texCoord * bary.y + patch[2].texCoord * bary.z;
					output.texCoord2 = patch[0].texCoord2 * bary.x + patch[1].texCoord2 * bary.y + patch[2].texCoord2 * bary.z;
					output.texCoord3 = patch[0].texCoord3 * bary.x + patch[1].texCoord3 * bary.y + patch[2].texCoord3 * bary.z;
					output.texCoord4 = patch[0].texCoord4 * bary.x + patch[1].texCoord4 * bary.y + patch[2].texCoord4 * bary.z;
					output.color = patch[0].color * bary.x + patch[1].color * bary.y + patch[2].color * bary.z;
					output.viewPos = patch[0].viewPos * bary.x + patch[1].viewPos * bary.y + patch[2].viewPos * bary.z;
					output.viewNormal = patch[0].viewNormal * bary.x + patch[1].viewNormal * bary.y + patch[2].viewNormal * bary.z;
					output.hitIndex = patch[0].hitIndex;
					output.nearClipDistance = patch[0].nearClipDistance * bary.x + patch[1].nearClipDistance * bary.y + patch[2].nearClipDistance * bary.z;

					float3 objPos = patch[0].objPos * bary.x + patch[1].objPos * bary.y + patch[2].objPos * bary.z;

					// Height map, centred on the pack's mean so flat areas stay where they are, times a
					// fade that reaches zero at the surface's own UV edges. Without the fade, two
					// surfaces meeting at an edge would be displaced differently and crack apart.
					float height = saturate((texHeight.SampleLevel(samplerTexHeight, output.texCoord, 0).r - 0.2) * 1.7) - 0.52;
					float2 edgeDistance = min(output.texCoord - UvBounds.xy, UvBounds.zw - output.texCoord);
					float2 fadeWidth = max((UvBounds.zw - UvBounds.xy) * 0.04, 1e-4);
					float fade = saturate(min(edgeDistance.x / fadeWidth.x, edgeDistance.y / fadeWidth.y));

					// Object space normal of this triangle, flipped towards the eye so the relief is
					// raised rather than pushed in.
					float3 p0 = patch[0].objPos;
					float3 p1 = patch[1].objPos;
					float3 p2 = patch[2].objPos;
					float3 edgeA = p1 - p0;
					float3 edgeB = p2 - p0;
					float3 edgeNormal = cross(edgeA, edgeB);
					float edgeLength = dot(edgeNormal, edgeNormal);
					float3 normal = edgeLength > 1e-12 ? edgeNormal * rsqrt(edgeLength) : float3(0.0, 0.0, 0.0);
					float3 centre = patch[0].viewPos + patch[1].viewPos + patch[2].viewPos;
					if (dot(mul((float3x3)ObjectToView, normal), centre) > 0.0)
						normal = -normal;

					// Bounded: whatever reaches this point, a surface can move by at most a few
					// units, so a bad parameter shows up as flat geometry, never as a vanished level.
					float nearFade = saturate((length(output.viewPos) - 96.0) / 256.0);
					float offset = clamp(height * fade, -1.0, 1.0) * min(max(TessParams.z, 0.0), 2.0) * nearFade;
					float3 displaced = objPos + normal * offset;
					float4 viewPosition = mul(ObjectToView, float4(displaced, 1.0));
					output.objPos = displaced;
					output.viewPos = viewPosition.xyz;
					output.nearClipDistance = dot(NearClip, viewPosition);
					output.pos = mul(ObjectToProjection, float4(displaced, 1.0));
					return output;
				}
			)";
		}
	else if (filename == "shaders/Scene.frag")
	{
		return R"(
			struct Input
			{
				float4 pos : SV_Position;
				uint flags : PixelFlags;
				float2 texCoord : PixelTexCoordOne;
				float2 texCoord2 : PixelTexCoordTwo;
				float2 texCoord3 : PixelTexCoordThree;
				float2 texCoord4 : PixelTexCoordFour;
				float4 color : PixelColor;
				float3 viewPos : PixelViewPos;
				float3 viewNormal : PixelViewNormal;
				float3 objPos : PixelObjPos;
				uint hitIndex : PixelHitIndex;
			};

			struct Output
			{
				float4 outColor : SV_Target0;
				uint outHitIndex : SV_Target1;
				float4 outNormal : SV_Target2;	// view space surface normal, encoded
				#if defined(DEPTHCLEAR)
				float outDepth : SV_Depth;
				#endif
			};

			SamplerState samplerTex;
			SamplerState samplerTexLightmap;
			SamplerState samplerTexMacro;
			SamplerState samplerTexDetail;
			SamplerState samplerTexBump;
			SamplerState samplerTexHeight;

			Texture2D tex;
			Texture2D texLightmap;
			Texture2D texMacro;
			Texture2D texDetail;
			Texture2D texBump;
			Texture2D texHeight;

			// Real level lights for the surface being drawn, in view space. Filled per draw.
			cbuffer PackLights : register(b1)
			{
				float4 PackParams;		// x lights, y mode, z relief scale, w per-pixel lighting
				float4 PackAmbient;		// rgb ambient, a scale glow
				float4 PackLightPos[8];
				float4 PackLightColor[8];
				float4 PackShadow[8];	// x = first shadow slice of this light, negative when none
				float4 PackShadowWorld[8];	// xyz = light position in world space, w = radius
			}

			Texture2DArray<float> PackShadowMap : register(t6);
			SamplerComparisonState PackShadowSampler : register(s6);

			static const float2 ShadowOffsets[4] = { float2(-0.5, -0.5), float2(0.5, -0.5), float2(-0.5, 0.5), float2(0.5, 0.5) };
			// Must match ShadowFaceSize in D3D11RenderDevice.h.
			#define SHADOW_FACE_SIZE 192.0

			float4 darkClamp(float4 c)
			{
				// Make all textures a little darker as some of the textures (i.e coronas) never become completely black as they should have
				float cutoff = 3.1/255.0;
				return float4(clamp((c.rgb - cutoff) / (1.0 - cutoff), 0.0, 1.0), c.a);
			}

			float4 textureTex(float2 uv) { return tex.Sample(samplerTex, uv); }
			float4 textureMacro(float2 uv) { return texMacro.Sample(samplerTexMacro, uv); }
			float4 textureLightmap(float2 uv) { return texLightmap.Sample(samplerTexLightmap, uv); }
			float4 textureDetail(float2 uv) { return texDetail.Sample(samplerTexDetail, uv); }

			// BSP polygons carry no tangents and the engine keeps no world space normal, so the
			// frame comes from screen space derivatives. It is stable within a polygon, which is
			// enough for relief shading and a small parallax offset.
			void packFrame(float3 viewPos, float2 uv, out float3 tangent, out float3 bitangent, out float3 normal)
			{
				float3 dpdx = ddx(viewPos);
				float3 dpdy = ddy(viewPos);
				float2 duvdx = ddx(uv);
				float2 duvdy = ddy(uv);

				tangent = dpdx * duvdy.y - dpdy * duvdx.y;
				normal = cross(dpdx, dpdy);
				// The length of that cross product is the pixel's world footprint, so it grows with
				// the square of the distance to the camera. Every dot product against it scaled the
				// same way: near the player n.l collapsed to zero and the light disappeared in a
				// sphere around the camera, while distant surfaces saturated to fully lit. A normal
				// is a direction, so normalise it here and use it for both shading and lighting.
				float normalLengthSqr = dot(normal, normal);
				normal = normalLengthSqr > 1e-12 ? normal * rsqrt(normalLengthSqr) : float3(0.0, 0.0, 1.0);
				if (dot(normal, normalize(-viewPos)) < 0.0)
					normal = -normal;
				tangent = normalize(tangent);
				bitangent = cross(normal, tangent);
				tangent = cross(bitangent, normal);
			}


			// Same falloff the CPU light system uses (VertexLight::LightDistanceFalloff).
			float lightFalloff(float distSqr)
			{
				float v = sqrt(distSqr + 0.0001);
				float v2 = v * v;
				float v3 = v2 * v;
				return min((1.0 + 2.0 * v3 - 3.0 * v2) / v, 1.0);
			}


			float packHeight(float2 uv, float2 uvDx, float2 uvDy)
			{
				// The pack's height maps only cover about 0.2 to 0.75; stretching that to 0..1
				// gives the march a usable range.
				return saturate((texHeight.SampleGrad(samplerTexHeight, uv, uvDx, uvDy).r - 0.2) * 1.7);
			}

			float3 packTangentNormal(float2 uv, float2 uvDx, float2 uvDy)
			{
				// The pack's maps are gentle (red and green sit close to 128), so the slope is
				// doubled before the frame is rebuilt, otherwise the relief barely reads.
				float2 xy = clamp((texBump.SampleGrad(samplerTexBump, uv, uvDx, uvDy).rg * 2.0 - 1.0) * 1.5, -1.0, 1.0);
				return float3(xy, sqrt(saturate(1.0 - dot(xy, xy))));
			}

			float3 packNormal(float2 uv, float3 tangent, float3 bitangent, float3 normal, float2 uvDx, float2 uvDy)
			{
				float3 tangentNormal = packTangentNormal(uv, uvDx, uvDy);
				return normalize(tangent * tangentNormal.x + bitangent * tangentNormal.y + normal * tangentNormal.z);
			}

			Output main(Input input)
			{
				Output output;

				float actorXBlending = (input.flags & 32) != 0 ? 1.5 : 1.0;
				float oneXBlending = (input.flags & 64) != 0 ? 1.0 : 2.0;

				bool hasBump = (input.flags & 128) != 0;
				bool hasHeight = (input.flags & 256) != 0;
				bool liveLighting = (input.flags & 2048) != 0;

				float2 uv = input.texCoord;
				// Derivatives of the untouched texture coordinates. The parallax shifts uv inside a
				// loop with a per-pixel trip count, and implicit derivatives taken after that jump
				// between pixels and select the coarsest mip, which smears the whole texture.
				float2 uvDx = ddx(input.texCoord);
				float2 uvDy = ddy(input.texCoord);
				float3 toEye = normalize(-input.viewPos);
				float3 tangent, bitangent, viewNormal;
				if (hasBump || hasHeight || liveLighting)
					packFrame(input.viewPos, uv, tangent, bitangent, viewNormal);

				// At 0% the pack must be invisible: no march at all, the wall is vanilla.
				// Offset mapping: one height sample, shifted along the view ray by how far the
				// texel sits from the surface average. The occlusion march this replaces always
				// found a hit (its last step compares against zero), so the low parts of the map -
				// the mortar - slid by almost the full depth while the bricks stayed put, and the
				// whole texture appeared to swim as soon as the slider left zero.
				if (hasHeight && PackParams.y > 0.001)
				{
					float3 eyeTangent = float3(dot(toEye, tangent), dot(toEye, bitangent), dot(toEye, viewNormal));
					float reliefScale = PackParams.z;
					float2 depthDir = (eyeTangent.xy / max(eyeTangent.z, 0.3)) * reliefScale;
					float depthLength = length(depthDir);
					if (depthLength > reliefScale)
						depthDir *= reliefScale / max(depthLength, 1e-5);
					depthDir *= saturate(1.0 - input.pos.w / 2500.0);	// fade out at range, it only shimmers there
					float height = packHeight(uv, uvDx, uvDy);
					uv += depthDir * (height - 0.5) * 2.0;
				}

				output.outColor = darkClamp(tex.SampleGrad(samplerTex, uv, uvDx, uvDy)) * input.color;
				output.outColor.rgb *= actorXBlending;

				if (hasBump)
				{
					float3 bumpNormal = packNormal(uv, tangent, bitangent, viewNormal, uvDx, uvDy);
					float shade = 1.0;	// with per-pixel lighting off the relief keeps its baked shading
					if (PackParams.w >= 0.5 && PackParams.y > 0.001)
					{
						// Shade the relief from the level's own lights, so a torch lights the side of
						// a brick that faces it. The baked lightmap stays the diffuse term and only
						// the ratio between the bent and the flat normal is applied, so shadows and
						// brightness survive.
						float litBump = 0.0;
						float litFlat = 0.0;
						int numLights = (int)PackParams.x;
						for (int i = 0; i < numLights; i++)
						{
							float3 lightVector = PackLightPos[i].xyz - input.viewPos;
							float lenSqr = dot(lightVector, lightVector);
							float distSqr = lenSqr * PackLightPos[i].w;
							if (distSqr >= 1.0)
								continue;

							float attenuation = lightFalloff(distSqr);
							float3 lightDir = lightVector * rsqrt(max(lenSqr, 1e-6));
							float weight = PackLightColor[i].r + PackLightColor[i].g + PackLightColor[i].b;
							litBump += weight * attenuation * saturate(dot(bumpNormal, lightDir));
							litFlat += weight * attenuation * saturate(dot(viewNormal, lightDir));
						}

						if (litFlat > 0.001)
						{
							shade = litBump / litFlat;
						}
						else
						{
							// Nothing reaches this surface. Unreal's lighting is mostly baked into the
							// lightmap, so inventing a light here just paints false shading over a
							// vanilla-looking wall; leave it as the lightmap has it.
							shade = 1.0;
						}
					}

					// The slider is the strength of the whole effect: at 0% the surface is exactly as
					// vanilla, and only real lights bend the relief above that.
					float reliefStrength = saturate(PackParams.y * PackParams.y) * 0.6;
					output.outColor.rgb *= lerp(1.0, clamp(shade, 0.85, 1.25), reliefStrength);
				}

				if ((input.flags & 512) != 0)
				{
					// Actor meshes: per-pixel version of VertexLight::GetVertexLight. The CPU passed the
					// actor's ambient colour, scale glow and lights for this draw, so this is the same
					// formula with an interpolated normal instead of per-vertex lighting.
					float3 actorNormal = normalize(input.viewNormal);
					float3 dynamicLight = float3(0.0, 0.0, 0.0);
					int actorLights = (int)PackParams.x;
					for (int i = 0; i < actorLights; i++)
					{
						float3 lightVector = PackLightPos[i].xyz - input.viewPos;
						float lenSqr = dot(lightVector, lightVector);
						float distSqr = lenSqr * PackLightPos[i].w;
						if (distSqr >= 1.0)
							continue;

						float attenuation = lightFalloff(distSqr);
						float3 lightDir = lightVector * rsqrt(max(lenSqr, 1e-6));
						float nDotL = (input.flags & 1024) != 0 ? abs(dot(actorNormal, lightDir)) : saturate(dot(actorNormal, lightDir));
						dynamicLight += PackLightColor[i].rgb * (attenuation * nDotL);
					}

					float3 lit = saturate((PackAmbient.rgb + dynamicLight * PackAmbient.a) * 3.0);
					output.outColor.rgb *= lit;
				}

				if ((input.flags & 2) != 0) // Macro texture
				{
					output.outColor *= darkClamp(textureMacro(input.texCoord3));
				}

				if ((input.flags & 2048) != 0)
				{
					// Live level lighting. Same formula the lightmap bake uses - the zone's
					// ambient plus every light's colour, falloff and n.l - but evaluated here,
					// so it follows the lights as they are now instead of a texture baked at
					// load. Shadows are the missing half: there is no shadow lookup yet.
					float3 lit = PackAmbient.rgb;
					int levelLights = (int)PackParams.x;
					for (int i = 0; i < levelLights; i++)
					{
						float3 lightVector = PackLightPos[i].xyz - input.viewPos;
						float lenSqr = dot(lightVector, lightVector);
						float distSqr = lenSqr * PackLightPos[i].w;
						if (distSqr >= 1.0)
							continue;

						float attenuation = lightFalloff(distSqr);
						float3 lightDir = lightVector * rsqrt(max(lenSqr, 1e-6));
						// Shadow lookup. The face and its basis are chosen the same way the depth pass
						// chose them, so a direction always reads the tile it was written to.
						float shadow = 1.0;
						if (PackShadow[i].x >= 0.0)
						{
							// input.objPos is the vertex position before the view transform, which is
							// world space for level geometry - the same space the cube was baked in.
							float3 toShadow = PackShadowWorld[i].xyz - input.objPos;
							float3 ad = abs(toShadow);
							float3 faceDirection;
							float3 faceRight;
							float3 faceUp;
							int face;
							// These six bases are the ones in D3D11RenderDevice.cpp, face for face:
							//   +X ( 1,0,0) right ( 0, 1,0) up (0,0,1)      -X (-1,0,0) right ( 0,-1,0) up (0,0,1)
							//   +Y ( 0,1,0) right (-1, 0,0) up (0,0,1)      -Y ( 0,-1,0) right ( 1, 0,0) up (0,0,1)
							//   +Z ( 0,0,1) right ( 1, 0,0) up (0,1,0)      -Z ( 0,0,-1) right ( 1, 0,0) up (0,-1,0)
							// A face is selected by the dominant axis of the direction to the light, which is
							// how the bake chose which tile to render into. Any difference here reads the
							// wrong part of a tile and compares depths that have nothing to do with the
							// fragment.
							float sign_ = 0.0;
							if (ad.x >= ad.y && ad.x >= ad.z)
							{
								sign_ = toShadow.x > 0.0 ? 1.0 : -1.0;
								face = sign_ > 0.0 ? 0 : 1;
								faceDirection = float3(sign_, 0.0, 0.0);
								faceRight = float3(0.0, sign_, 0.0);
								faceUp = float3(0.0, 0.0, 1.0);
							}
							else if (ad.y >= ad.z)
							{
								sign_ = toShadow.y > 0.0 ? 1.0 : -1.0;
								face = sign_ > 0.0 ? 2 : 3;
								faceDirection = float3(0.0, sign_, 0.0);
								faceRight = float3(-sign_, 0.0, 0.0);
								faceUp = float3(0.0, 0.0, 1.0);
							}
							else
							{
								sign_ = toShadow.z > 0.0 ? 1.0 : -1.0;
								face = sign_ > 0.0 ? 4 : 5;
								faceDirection = float3(0.0, 0.0, sign_);
								faceRight = float3(1.0, 0.0, 0.0);
								faceUp = float3(0.0, sign_, 0.0);
							}

							float farZ = max(PackShadowWorld[i].w, 8.0);
							float axis = max(dot(toShadow, faceDirection), 0.01);
							// Linear in distance from the light, matching the depth the bake writes.
							float reference = saturate((axis - 1.0) / max(farZ - 1.0, 0.001));
							float2 uv = float2(0.5 + 0.5 * dot(toShadow, faceRight) / axis, 0.5 - 0.5 * dot(toShadow, faceUp) / axis);
							float slice = PackShadow[i].x + (float)face;
							// One texel spans 2 * axis / SHADOW_FACE_SIZE world units on a 90 degree face,
							// so the depth a texel stores can differ from the fragment's own by that much.
							// A constant bias smaller than that self-shadows and crawls as the camera moves
							// (the flicker); scale it with the footprint instead.
							float texelWorld = axis * (2.0 / SHADOW_FACE_SIZE);
							float bias = (texelWorld * 1.5 + 2.0) / max(farZ - 1.0, 1.0);

							float total = 0.0;
							for (int tap = 0; tap < 4; tap++)
							{
								float2 offset = ShadowOffsets[tap] * (1.0 / SHADOW_FACE_SIZE);
								total += PackShadowMap.SampleCmpLevelZero(PackShadowSampler, float3(uv + offset, slice), reference - bias);
							}
							shadow = total * 0.25;
						}
						lit += PackLightColor[i].rgb * (attenuation * saturate(dot(viewNormal, lightDir)) * shadow);
					}
					output.outColor.rgb *= saturate(lit) * oneXBlending;
				}
				else if ((input.flags & 1) != 0) // Lightmap
				{
					output.outColor.rgb *= textureLightmap(input.texCoord2).rgb * oneXBlending;
				}

				if ((input.flags & 4) != 0) // Detail texture
				{
					float fadedistance = 380.0f;
					float a = clamp(2.0f - (1.0f / input.pos.w) / fadedistance, 0.0f, 1.0f);
					float4 detailColor = (textureDetail(input.texCoord4) - 0.5) * 0.5 + 1.0;
					output.outColor.rgb = lerp(output.outColor.rgb, output.outColor.rgb * detailColor.rgb, a);
				}
				else if ((input.flags & 8) != 0) // Fog map
				{
					float4 fogcolor = textureDetail(input.texCoord4);
					output.outColor.rgb = fogcolor.rgb + output.outColor.rgb * (1.0 - fogcolor.a);
				}
				else if ((input.flags & 16) != 0) // Fog color
				{
					float4 fogcolor = float4(input.texCoord2, input.texCoord3);
					output.outColor.rgb = fogcolor.rgb + output.outColor.rgb * (1.0 - fogcolor.a);
				}

				#if defined(DEPTHCLEAR)
				output.outDepth = 1000000.0;
				#endif
				#if defined(ALPHATEST)
				if (output.outColor.a < 0.5) discard;
				#endif

				output.outColor = clamp(output.outColor, 0.0, 1.0);

				output.outHitIndex = input.hitIndex;
				// The geometric normal, before any bump or relief detail: that is what a bounce ray
				// needs, and bump noise in it would show up as grain in the gather. Guarded, because
				// a zero normal normalised is a NaN, and a NaN in this buffer poisons every ray that
				// samples it.
				float normalLength = length(input.viewNormal);
				float3 surfaceNormal = normalLength > 1e-4 ? input.viewNormal / normalLength : float3(0.0, 0.0, -1.0);
				output.outNormal = float4(surfaceNormal * 0.5 + 0.5, 1.0);
				return output;
			}
		)";
	}
	else if (filename == "shaders/PPStep.vert")
	{
		return R"(
			struct Input
			{
				float2 pos : AttrPos;
			};

			struct Output
			{
				float4 pos : SV_Position;
				float2 texCoord : PixelTexCoord;
			};

			Output main(Input input)
			{
				Output output;
				output.pos = float4(input.pos, 0.0, 1.0);
				output.texCoord = input.pos * 0.5 + 0.5;
				return output;
			}
		)";
	}
	else if (filename == "shaders/GI.frag")
	{
		return R"(
			struct Input
			{
				float4 fragCoord : SV_Position;
				float2 texCoord : PixelTexCoord;
			};

			struct Output
			{
				float4 outColor : SV_Target;
			};

			cbuffer GIPushConstants
			{
				float4x4 ViewToClip;
				float4 ProjParams;	// x = near, y = far, z = tan(fov/2), w = aspect
				float4 GIParams;	// x = strength, y = radius, z = steps, w = frame
				float4 Screen;		// xy = gi size, zw = scene size
				float4x4 CameraToWorld;
				float4x4 WorldToViewPrev;
				float4x4 ProjectionPrev;
				float4 HistoryParams;	// x = history valid, y = how much to keep
				float4 GridMin;		// xyz = world min, w = volume present
				float4 GridExtent;	// xyz = world extent, w = occlusion strength
				float4 GridDims;
			}

			SamplerState samplerTex
			{
				Filter = MIN_MAG_MIP_LINEAR;
				AddressU = Clamp;
				AddressV = Clamp;
			};

			// Register order matters: t0 = scene colour, t1 = depth, t2 = history. That is exactly
			// how the pass binds them, and a texture declared in the wrong place silently receives
			// its neighbour's data.
			Texture2D tex;

			#if defined(GI_MSAA)
			Texture2DMS<float> texDepth;
			#else
			Texture2D<float> texDepth;
			#endif

			Texture2D<float4> texHistory;
			Texture2D<float4> texNormal;

			// The level's baked irradiance volume, sampled by world position.
			Texture3D<float4> texGrid : register(t4);
			SamplerState samplerGrid : register(s1)
			{
				Filter = MIN_MAG_MIP_LINEAR;
				AddressU = Clamp;
				AddressV = Clamp;
				AddressW = Clamp;
			};

			float sampleDepth(float2 uv)
			{
				int2 p = clamp(int2(uv * Screen.zw), int2(0, 0), int2(Screen.zw) - 1);
				#if defined(GI_MSAA)
				return texDepth.Load(p, 0);
				#else
				return texDepth.Load(int3(p, 0));
				#endif
			}

			// Left handed frustum, z in 0..1: view depth comes straight out of the stored value.
			float3 viewPosFromDepth(float2 uv, float d)
			{
				float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
				float z = ProjParams.x / max(1.0 - d * ((ProjParams.y - ProjParams.x) / ProjParams.y), 1e-6);
				// The frustum is x = +-tan(fov/2), y = +-tan(fov/2) * aspect (aspect here is FY/FX).
				return float3(ndc.x * z * ProjParams.z, ndc.y * z * ProjParams.z * ProjParams.w, z);
			}

			// Normal of the surface at a pixel, fitted from the reconstructed plane either side of it,
			// and turned to face the eye.
			float3 normalAt(float2 uv, float3 pos, float2 texel)
			{
				float3 posR = viewPosFromDepth(uv + float2(texel.x, 0.0), sampleDepth(uv + float2(texel.x, 0.0)));
				float3 posU = viewPosFromDepth(uv + float2(0.0, texel.y), sampleDepth(uv + float2(0.0, texel.y)));
				float3 n = cross(posR - pos, posU - pos);
				float len = length(n);
				if (len < 1e-8)
					return float3(0.0, 0.0, -1.0);
				n /= len;
				return dot(n, -pos) < 0.0 ? -n : n;
			}

			// Scene colour carries texture detail, and copying that detail onto the receiving surface
			// is what reads as a reflection rather than as bounced light. Four offset taps per hit,
			// spread further the further the hit is, reduce it to the colour of the surface instead.
			float3 sampleRadiance(float2 uv, float spreadTexels)
			{
				float2 o = spreadTexels / Screen.zw;
				float3 c = tex.SampleLevel(samplerTex, uv, 0).rgb * 2.0;
				c += tex.SampleLevel(samplerTex, uv + float2(o.x, 0.0), 0).rgb;
				c += tex.SampleLevel(samplerTex, uv - float2(o.x, 0.0), 0).rgb;
				c += tex.SampleLevel(samplerTex, uv + float2(0.0, o.y), 0).rgb;
				c += tex.SampleLevel(samplerTex, uv - float2(0.0, o.y), 0).rgb;
				return min(c / 6.0, float3(1.0, 1.0, 1.0));
			}

			// The surface normal, from the scene pass when it is there, and from the depth
			// derivatives when it is not. The buffer is the better source, but a pixel the surface
			// pass did not write decodes to zero length, and a zero normal sends every ray into the
			// wall behind the surface, which returns no light at all.
			float3 sampleNormal(float2 uv, float3 pos, float2 texel)
			{
				int2 p = clamp(int2(uv * Screen.zw), int2(0, 0), int2(Screen.zw) - 1);
				float3 n = texNormal.Load(int3(p, 0)).xyz * 2.0 - 1.0;
				float len = length(n);
				if (len > 0.5)
					return n / len;
				return normalAt(uv, pos, texel);
			}

			// Contact occlusion from the depth buffer alone. Eight taps on a fixed disc, so the
			// pattern is the same in every frame and nothing crawls. The volume knows the room;
			// this knows what the room is currently holding.
			float screenSpaceOcclusion(float2 uv, float3 pos, float3 n)
			{
				float2 disc[8] = {
					float2(0.32, 0.00), float2(-0.32, 0.00), float2(0.00, 0.32), float2(0.00, -0.32),
					float2(0.23, 0.23), float2(-0.23, 0.23), float2(0.23, -0.23), float2(-0.23, -0.23)
				};
				float radius = clamp(abs(pos.z) * 0.09, 8.0, 64.0);
				float2 stepUv = radius / max(abs(pos.z) * 2.0 * ProjParams.z, 0.001);
				float occluded = 0.0;
				for (int i = 0; i < 8; i++)
				{
					float2 suv = uv + disc[i] * stepUv;
					float sd = sampleDepth(suv);
					if (sd >= 0.9999 || sd <= 0.0)
						continue;
					float3 d = viewPosFromDepth(suv, sd) - pos;
					float dist = length(d);
					if (dist < 0.01 || dist > radius)
						continue;
					float facing = dot(n, d / dist);
					if (facing > 0.0)
						occluded += facing * saturate(1.0 - dist / radius);
				}
				return saturate(1.0 - occluded * 0.55);
			}

			Output main(Input input)
			{
				Output output;
				float2 uv = input.texCoord;
				float depth = sampleDepth(uv);

				// Nothing was drawn here: no surface to bounce off.
				if (depth >= 0.9999 || depth <= 0.0)
				{
					output.outColor = float4(0.0, 0.0, 0.0, 0.0);
					return output;
				}

				float3 pos = viewPosFromDepth(uv, depth);
				float2 texel = 1.0 / Screen.zw;

				// The baked volume. Its light was computed once, in world space, from the level's
				// own lights and geometry, so it cannot follow the camera, and nothing in it is
				// rebuilt per frame, so it cannot flicker.
				if (GridMin.w > 0.5)
				{
					float3 world = mul(CameraToWorld, float4(pos, 1.0)).xyz;
					float3 cellUv = (world - GridMin.xyz) / max(GridExtent.xyz, float3(1.0, 1.0, 1.0));
					float4 cell = texGrid.SampleLevel(samplerGrid, cellUv, 0);
					float3 n = sampleNormal(uv, pos, texel);
					float ssao = screenSpaceOcclusion(uv, pos, n);
					float open = saturate(cell.a) * lerp(1.0, ssao, 0.75);
					output.outColor = float4(saturate(cell.rgb), saturate(open));
					return output;
				}

				// A silhouette has no usable normal, and rays fired from one land on whatever is
				// behind the object, changing every time the camera moves. Contribute nothing.
				float spread = 0.0;
				float zRight = viewPosFromDepth(uv + float2(texel.x, 0.0), sampleDepth(uv + float2(texel.x, 0.0))).z;
				float zLeft = viewPosFromDepth(uv - float2(texel.x, 0.0), sampleDepth(uv - float2(texel.x, 0.0))).z;
				float zDown = viewPosFromDepth(uv + float2(0.0, texel.y), sampleDepth(uv + float2(0.0, texel.y))).z;
				float zUp = viewPosFromDepth(uv - float2(0.0, texel.y), sampleDepth(uv - float2(0.0, texel.y))).z;
				spread = max(max(abs(zRight - pos.z), abs(zLeft - pos.z)), max(abs(zDown - pos.z), abs(zUp - pos.z)));
				if (spread > max(pos.z * 0.08, 4.0))
				{
					output.outColor = float4(0.0, 0.0, 0.0, 0.0);
					return output;
				}

				// Straight from the surface pass. A normal fitted from four depth taps is wrong at
				// every curved edge, and wrong normals are exactly what made this noisy.
				float3 n = sampleNormal(uv, pos, texel);
				float3 tangent = normalize(abs(n.z) < 0.9 ? cross(n, float3(0.0, 0.0, 1.0)) : cross(n, float3(1.0, 0.0, 0.0)));
				float3 bitangent = cross(n, tangent);

				float radius = max(GIParams.y, 1.0);
				int steps = (int)max(GIParams.z, 1.0);

				// Hemisphere rays, not a picture of the screen. Every pixel uses the same golden angle
				// spiral, so there is no per pixel randomness to break up into grain, and a hit is a
				// real point on real geometry: it does not slide when the camera turns.
				const int rays = 12;
				float3 indirect = float3(0.0, 0.0, 0.0);
				float hits = 0.0;

				for (int i = 0; i < rays; i++)
				{
					float ring = sqrt(((float)i + 0.5) / (float)rays);
					float angle = (float)i * 2.39996323;
					float3 dir = normalize(tangent * (ring * cos(angle)) + bitangent * (ring * sin(angle)) +
						n * sqrt(max(1.0 - ring * ring, 0.0)));

					float previous = 0.0;
					for (int s = 1; s <= steps; s++)
					{
						// Quadratic spacing: dense where the ray leaves the surface, sparse far away.
						float span = (float)s / (float)steps;
						float t = radius * span * span;
						float3 p = pos + dir * t;

						float4 clip = mul(ViewToClip, float4(p, 1.0));
						if (clip.w <= 0.0)
							break;

						float2 huv = float2(clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5);
						if (huv.x < 0.0 || huv.x > 1.0 || huv.y < 0.0 || huv.y > 1.0)
							break;

						float hd = sampleDepth(huv);
						if (hd >= 0.9999)
						{
							previous = t;
							continue;
						}

						float3 hp = viewPosFromDepth(huv, hd);
						float difference = hp.z - p.z;
						// The tolerance has to cover the gap the ray just crossed, or thin geometry is
						// stepped straight through and the hit depends on where the camera put it.
						float thickness = max(t - previous, 6.0);

						// Depth alone is not a hit test. A ray can pass far to the side of a surface
						// while differing by only a few units in z, and accepting that painted the
						// colour of the floor onto the underside of objects above it. The sampled
						// point also has to be near the ray itself.
						float3 toHit = hp - p;
						float along = dot(toHit, dir);
						float lateral = length(toHit - dir * along);

						if (difference > 0.0 && difference < thickness && lateral < thickness * 2.0)
						{
							float3 hitNormal = sampleNormal(huv, hp, texel);
							// Two cosines: how far the hit surface faces the ray, and how far the
							// receiving surface faces the ray. Single power falloff, because squaring
							// it left the term too dim to see once the divisor stopped inflating it.
							float facing = saturate(dot(hitNormal, -dir));
							float cosReceive = saturate(dot(n, dir));
							float atten = saturate(1.0 - t / radius);
							// One tap. The five tap spread in 1.56 was doing the heavy lifting of a
							// denoise chain we do not have, and it read as streaks rather than as a
							// colour, so it is out until there is a filter worth feeding.
							indirect += min(tex.SampleLevel(samplerTex, huv, 0).rgb, float3(1.0, 1.0, 1.0)) *
								(facing * cosReceive * atten);
							hits += 1.0;
							break;
						}

						if (difference < -thickness)
							break;

						previous = t;
					}
				}

				// Fixed divisor. Dividing by the weight that happened to be accumulated is what made
				// earlier builds sparkle: a pixel with one distant hit was multiplied up to the
				// brightness of a pixel with twelve good ones.
				// A surface's visible hemisphere points at the camera, so most of its rays leave
				// through empty space behind the viewer and never hit anything. Dividing by all
				// twelve rays therefore threw away most of the light that was found: measured at
				// 1/128 of a colour, which is why the effect was only barely there. Divide by the
				// hits instead, but never by fewer than two, so a pixel with a single distant hit
				// cannot be multiplied up into a sparkle.
				float divisor = max(hits, 2.0);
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
							// Alpha is the view depth of the surface that produced the history
							// value. If it does not match where this pixel was, that surface was not
							// visible last frame and there is nothing valid to reuse.
							float tolerance = max(abs(prevView.z) * 0.05, 2.0);
							if (history.a > 0.0 && abs(history.a - prevView.z) < tolerance)
								gi = lerp(gi, history.rgb, saturate(HistoryParams.y));
						}
					}
				}

				output.outColor = float4(gi, pos.z);
				return output;
			}
		)";
	}
	else if (filename == "shaders/GIAO.frag")
	{
		return R"(
			struct Input
			{
				float4 fragCoord : SV_Position;
				float2 texCoord : PixelTexCoord;
			};

			struct Output
			{
				float4 outColor : SV_Target;
			};

			cbuffer GIPushConstants
			{
				float4x4 ViewToClip;
				float4 ProjParams;
				float4 GIParams;
				float4 Screen;
				float4x4 CameraToWorld;
				float4x4 WorldToViewPrev;
				float4x4 ProjectionPrev;
				float4 HistoryParams;
				float4 GridMin;
				float4 GridExtent;
				float4 GridDims;
			}

			SamplerState samplerTex
			{
				Filter = MIN_MAG_MIP_LINEAR;
				AddressU = Clamp;
				AddressV = Clamp;
			};

			// Alpha of the gi buffer is how open the surface is, one below any occlusion.
			Texture2D tex;

			Output main(Input input)
			{
				Output output;
				float open = saturate(tex.SampleLevel(samplerTex, input.texCoord, 0).a);
				// Drawn with a multiply blend: one leaves the pixel alone, less than one darkens it.
				float ao = lerp(1.0, open, saturate(GridExtent.w));
				output.outColor = float4(ao, ao, ao, 1.0);
				return output;
			}
		)";
	}
	else if (filename == "shaders/GIDenoise.frag")
	{
		return R"(
			struct Input
			{
				float4 fragCoord : SV_Position;
				float2 texCoord : PixelTexCoord;
			};

			struct Output
			{
				float4 outColor : SV_Target;
			};

			cbuffer GIPushConstants
			{
				float4x4 ViewToClip;
				float4 ProjParams;	// x = near, y = far, z = tan(fov/2), w = aspect
				float4 GIParams;	// x = strength, y = radius, z = steps, w = frame
				float4 Screen;		// xy = gi size, zw = scene size
				float4x4 CameraToWorld;
				float4x4 WorldToViewPrev;
				float4x4 ProjectionPrev;
				float4 HistoryParams;
			}

			SamplerState samplerTex
			{
				Filter = MIN_MAG_MIP_LINEAR;
				AddressU = Clamp;
				AddressV = Clamp;
			};

			// t0 = gather, t1 = depth. Declaration order is binding order.
			Texture2D tex;
			Texture2D<float> texDepth;

			float sampleDepth(float2 uv)
			{
				int2 p = clamp(int2(uv * Screen.zw), int2(0, 0), int2(Screen.zw) - 1);
				return texDepth.Load(int3(p, 0));
			}

			float3 viewPos(float2 uv, float d)
			{
				float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
				float z = ProjParams.x / max(1.0 - d * ((ProjParams.y - ProjParams.x) / ProjParams.y), 1e-6);
				return float3(ndc.x * z * ProjParams.z, ndc.y * z * ProjParams.z * ProjParams.w, z);
			}

			float3 normalAt(float2 uv, float3 pos, float2 texel)
			{
				float3 posR = viewPos(uv + float2(texel.x, 0.0), sampleDepth(uv + float2(texel.x, 0.0)));
				float3 posU = viewPos(uv + float2(0.0, texel.y), sampleDepth(uv + float2(0.0, texel.y)));
				float3 n = cross(posR - pos, posU - pos);
				float len = length(n);
				if (len < 1e-8)
					return float3(0.0, 0.0, -1.0);
				n /= len;
				return dot(n, -pos) < 0.0 ? -n : n;
			}

			// One axis per pass. A handful of rays can only ever produce a coarse term, and a spread
			// that respects surface boundaries is what turns it into a smooth one. Blurring without
			// that test is what smears light across silhouettes.
			Output main(Input input)
			{
				Output output;
				float2 uv = input.texCoord;
				float d0 = sampleDepth(uv);

				if (d0 >= 0.9999 || d0 <= 0.0)
				{
					output.outColor = float4(0.0, 0.0, 0.0, 0.0);
					return output;
				}

				float3 p0 = viewPos(uv, d0);
				float2 sceneTexel = 1.0 / Screen.zw;
				float3 n0 = normalAt(uv, p0, sceneTexel);

				#if defined(DENOISE_HORIZONTAL)
					float2 axis = float2(1.0 / Screen.x, 0.0);
				#else
					float2 axis = float2(0.0, 1.0 / Screen.y);
				#endif

				float3 acc = tex.SampleLevel(samplerTex, uv, 0).rgb;
				float weightSum = 1.0;

				[unroll]
				for (int i = -3; i <= 3; i++)
				{
					if (i == 0)
						continue;

					float2 suv = uv + axis * (float)i * 1.5;
					if (suv.x < 0.0 || suv.x > 1.0 || suv.y < 0.0 || suv.y > 1.0)
						continue;

					float sd = sampleDepth(suv);
					if (sd >= 0.9999)
						continue;

					float3 sp = viewPos(suv, sd);
					float3 sn = normalAt(suv, sp, sceneTexel);

					// Same surface only: close in depth, and facing roughly the same way.
					float depthAgree = saturate(1.0 - abs(sp.z - p0.z) / max(p0.z * 0.04, 1.0));
					float normalAgree = saturate(dot(sn, n0));
					float w = depthAgree * depthAgree * normalAgree * normalAgree * normalAgree * normalAgree;
					w /= 1.0 + abs((float)i) * 0.5;

					if (w <= 0.0)
						continue;

					acc += tex.SampleLevel(samplerTex, suv, 0).rgb * w;
					weightSum += w;
				}

				// Alpha carries the view depth for the history test next frame.
				output.outColor = float4(acc / weightSum, p0.z);
				return output;
			}
		)";
	}
	else if (filename == "shaders/GIComposite.frag")
	{
		return R"(
			struct Input
			{
				float4 fragCoord : SV_Position;
				float2 texCoord : PixelTexCoord;
			};

			struct Output
			{
				float4 outColor : SV_Target;
			};

			cbuffer GIPushConstants
			{
				float4x4 ViewToClip;
				float4 ProjParams;
				float4 GIParams;
				float4 Screen;
				float4x4 CameraToWorld;
				float4x4 WorldToViewPrev;
				float4x4 ProjectionPrev;
				float4 HistoryParams;
				float4 GridMin;
				float4 GridExtent;
				float4 GridDims;
			}

			SamplerState samplerTex
			{
				Filter = MIN_MAG_MIP_LINEAR;
				AddressU = Clamp;
				AddressV = Clamp;
			};

			Texture2D tex;
			Texture2D<float> texDepth;

			float viewZ(float2 uv)
			{
				int2 p = clamp(int2(uv * Screen.zw), int2(0, 0), int2(Screen.zw) - 1);
				float d = texDepth.Load(int3(p, 0));
				return ProjParams.x / max(1.0 - d * ((ProjParams.y - ProjParams.x) / ProjParams.y), 1e-6);
			}

			// Blurring across a depth discontinuity is what turns every silhouette into a halo that
			// slides over the image, so a tap only counts as far as its surface matches the centre.
			float3 tapAt(float2 uv, float centreZ, float scale)
			{
				float d = tex.SampleLevel(samplerTex, uv, 0).rgb;
				float w = saturate(1.0 - abs(viewZ(uv) - centreZ) / max(centreZ * 0.12, 1.0));
				return d * (w * scale);
			}

			Output main(Input input)
			{
				Output output;
				float2 texel = 1.0 / Screen.zw;
				float centreZ = viewZ(input.texCoord);
				float3 c = tapAt(input.texCoord, centreZ, 0.4);
				c += tapAt(input.texCoord + float2( 1.5,  0.5) * texel, centreZ, 0.15);
				c += tapAt(input.texCoord + float2(-1.5, -0.5) * texel, centreZ, 0.15);
				c += tapAt(input.texCoord + float2( 0.5, -1.5) * texel, centreZ, 0.15);
				c += tapAt(input.texCoord + float2(-0.5,  1.5) * texel, centreZ, 0.15);
				output.outColor = float4(c * GIParams.x, 1.0);
				return output;
			}
		)";
	}
	else if (filename == "shaders/Present.frag")
	{
		return R"(
			struct Input
			{
				float4 fragCoord : SV_Position;
				float2 texCoord : PixelTexCoord;
			};

			struct Output
			{
				float4 outColor : SV_Target;
			};

			cbuffer PresentPushConstants
			{
				float Contrast;
				float Saturation;
				float Brightness;
				float HdrScale;
				float4 GammaCorrection;
			}

			SamplerState samplerTex
			{
				Filter = MIN_MAG_MIP_LINEAR;
				AddressU = Clamp;
				AddressV = Clamp;
			};

			SamplerState samplerDither
			{
				Filter = MIN_MAG_MIP_POINT;
				AddressU = Wrap;
				AddressV = Wrap;
			};

			Texture2D tex;
			Texture2D texDither;

			float3 dither(float3 c, float4 FragCoord)
			{
				float2 texSize;
				texDither.GetDimensions(texSize.x, texSize.y);
				float threshold = texDither.Sample(samplerDither, FragCoord.xy / texSize).r;
				return floor(c.rgb * 255.0 + threshold) / 255.0;
			}

			float3 linearHdr(float3 c)
			{
				return pow(c, float3(2.2, 2.2, 2.2)) * HdrScale;
			}

			#if defined(GAMMA_MODE_D3D9)

			float3 gammaCorrect(float3 c)
			{
				return pow(c, GammaCorrection.xyz);
			}

			#elif defined(GAMMA_MODE_XOPENGL)

			// Returns maximum of first 3 components
			float max3( float3 v)
			{
				return max(max(v.x, v.y), v.z);
			}
			float max3( float4 v)
			{
				return max(max(v.x, v.y), v.z);
			}

			// Returns square of argument
			float square_f( float f)
			{
				return f*f;
			}

			float3 gammaCorrect(float3 c)
			{
				c = clamp(c, 0.0, 1.0); // XOpenGLDrv doesn't use a half-float scene buffer

				if (GammaCorrection.w > 1.0)
				{
					// Obtains a multiplier required to offset value according to the following
					// formula: ((1 - (2 * value - 1)^2) * 0.25)
					// It has the shape of a parabola with roots in 0,1 and maximum at f(x=0.5)=0.25
					float CCValue = max(max3(c), 0.001);
					float CC = (1.0 - square_f(2.0 * CCValue - 1.0)) * 0.25  * (GammaCorrection.w - 1.0);
					c = clamp( c * ((CCValue+CC) / CCValue), 0.0, 1.0);
				}
				else if (GammaCorrection.w < 1.0)
				{
					// Downscale brightness
					c *= GammaCorrection.w;
				}

				return pow(c, GammaCorrection.xyz);
			}

			#endif

			#if defined(COLOR_CORRECT_MODE0)
			float3 colorCorrect(float3 c)
			{
				float v = c.r + c.g + c.b;
				float3 valgray = float3(v, v, v) * (1 - Saturation) / 3 + c * Saturation;
				float3 val = valgray * Contrast - (Contrast - 1.0) * 0.5;
				val += Brightness * 0.5;
				return max(val, float3(0.0, 0.0, 0.0));
			}
			#elif defined(COLOR_CORRECT_MODE1)
			float3 colorCorrect(float3 c)
			{
				float v = dot(c, float3(0.3, 0.56, 0.14));
				float3 valgray = lerp(float3(v, v, v), c, Saturation);
				float3 val = valgray * Contrast - (Contrast - 1.0) * 0.5;
				val += Brightness * 0.5;
				return max(val, float3(0.0, 0.0, 0.0));
			}
			#elif defined(COLOR_CORRECT_MODE2)
			float3 colorCorrect(float3 c)
			{
				float v = pow(dot(pow(c, float3(2.2, 2.2, 2.2)), float3(0.2126, 0.7152, 0.0722)), 1.0/2.2);
				float3 valgray = lerp(float3(v, v, v), c, Saturation);
				float3 val = valgray * Contrast - (Contrast - 1.0) * 0.5;
				val += Brightness * 0.5;
				return max(val, float3(0.0, 0.0, 0.0));
			}
			#else
			float3 colorCorrect(float3 c) { return c; }
			#endif

			Output main(Input input)
			{
				Output output;
				float3 color = gammaCorrect(colorCorrect(tex.Sample(samplerTex, input.texCoord).rgb));
			#if defined(HDR_MODE)
				output.outColor = float4(linearHdr(color), 1.0f);
			#else
				output.outColor = float4(dither(color, input.fragCoord), 1.0f);
			#endif
				return output;
			}
		)";
	}
	else if (filename == "shaders/HitResolve.frag")
	{
		return R"(
			struct Input
			{
				float4 fragCoord : SV_Position;
				float2 texCoord : PixelTexCoord;
			};

			struct Output
			{
				uint outHitIndex : SV_Target;
			};

			Texture2DMS<uint> tex;

			Output main(Input input)
			{
				Output output;
				output.outHitIndex = tex.Load(int2(input.fragCoord.xy), 0);
				return output;
			}
		)";
	}
	else if (filename == "shaders/BloomExtract.frag")
	{
		return R"(
			struct Input
			{
				float4 fragCoord : SV_Position;
				float2 texCoord : PixelTexCoord;
			};

			struct Output
			{
				float4 outColor : SV_Target;
			};

			SamplerState samplerTex
			{
				Filter = MIN_MAG_MIP_LINEAR;
				AddressU = Clamp;
				AddressV = Clamp;
			};

			Texture2D tex;

			Output main(Input input)
			{
				Output output;
				output.outColor = float4(max(tex.Sample(samplerTex, input.texCoord).rgb - 1.0, 0.0), 0.0);
				return output;
			}
		)";
	}
	else if (filename == "shaders/BloomCombine.frag")
	{
		return R"(
			struct Input
			{
				float4 fragCoord : SV_Position;
				float2 texCoord : PixelTexCoord;
			};

			struct Output
			{
				float4 outColor : SV_Target;
			};

			SamplerState samplerTex
			{
				Filter = MIN_MAG_MIP_LINEAR;
				AddressU = Clamp;
				AddressV = Clamp;
			};

			Texture2D tex;

			Output main(Input input)
			{
				Output output;
				output.outColor = tex.Sample(samplerTex, input.texCoord);
				return output;
			}
		)";
	}
	else if (filename == "shaders/Blur.frag")
	{
		return R"(
			struct Input
			{
				float4 fragCoord : SV_Position;
				float2 texCoord : PixelTexCoord;
			};

			struct Output
			{
				float4 outColor : SV_Target;
			};

			cbuffer BloomPushConstants
			{
				float SampleWeights0;
				float SampleWeights1;
				float SampleWeights2;
				float SampleWeights3;
				float SampleWeights4;
				float SampleWeights5;
				float SampleWeights6;
				float SampleWeights7;
			}

			SamplerState samplerTex
			{
				Filter = MIN_MAG_MIP_LINEAR;
				AddressU = Clamp;
				AddressV = Clamp;
			};

			Texture2D tex;

			Output main(Input input)
			{
				Output output;
			#if defined(BLUR_HORIZONTAL)
				output.outColor =
					tex.Sample(samplerTex, input.texCoord, int2( 0, 0)) * SampleWeights0 +
					tex.Sample(samplerTex, input.texCoord, int2( 1, 0)) * SampleWeights1 +
					tex.Sample(samplerTex, input.texCoord, int2(-1, 0)) * SampleWeights2 +
					tex.Sample(samplerTex, input.texCoord, int2( 2, 0)) * SampleWeights3 +
					tex.Sample(samplerTex, input.texCoord, int2(-2, 0)) * SampleWeights4 +
					tex.Sample(samplerTex, input.texCoord, int2( 3, 0)) * SampleWeights5 +
					tex.Sample(samplerTex, input.texCoord, int2(-3, 0)) * SampleWeights6;
			#else
				output.outColor =
					tex.Sample(samplerTex, input.texCoord, int2(0, 0)) * SampleWeights0 +
					tex.Sample(samplerTex, input.texCoord, int2(0, 1)) * SampleWeights1 +
					tex.Sample(samplerTex, input.texCoord, int2(0,-1)) * SampleWeights2 +
					tex.Sample(samplerTex, input.texCoord, int2(0, 2)) * SampleWeights3 +
					tex.Sample(samplerTex, input.texCoord, int2(0,-2)) * SampleWeights4 +
					tex.Sample(samplerTex, input.texCoord, int2(0, 3)) * SampleWeights5 +
					tex.Sample(samplerTex, input.texCoord, int2(0,-3)) * SampleWeights6;
			#endif
				return output;
			}
		)";
	}

	return {};
}
