
#include "Precomp.h"
#include "D3D11FileResource.h"

// I probably should find a less brain dead way of doing this. :)

std::string D3D11FileResource::readAllText(const std::string& filename)
{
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
				uint hitIndex : PixelHitIndex;
			};

			struct Output
			{
				float4 outColor : SV_Target0;
				uint outHitIndex : SV_Target1;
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
			}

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

				float2 uv = input.texCoord;
				// Derivatives of the untouched texture coordinates. The parallax shifts uv inside a
				// loop with a per-pixel trip count, and implicit derivatives taken after that jump
				// between pixels and select the coarsest mip, which smears the whole texture.
				float2 uvDx = ddx(input.texCoord);
				float2 uvDy = ddy(input.texCoord);
				float3 toEye = normalize(-input.viewPos);
				float3 tangent, bitangent, viewNormal;
				if (hasBump || hasHeight)
					packFrame(input.viewPos, uv, tangent, bitangent, viewNormal);

				// At 0% the pack must be invisible: no march at all, the wall is vanilla.
				if (hasHeight && PackParams.y > 0.001)
				{
					// Occlusion march along the view ray in tangent space. The ray starts at the
					// surface (height 1) and walks down to the base while the UV follows the view
					// direction; the first step where the height field rises above the ray is the
					// visible texel. The hit depth is centred on the mean height, so flat areas
					// stay put instead of the whole texture sliding outwards.
					float3 eyeTangent = float3(dot(toEye, tangent), dot(toEye, bitangent), dot(toEye, viewNormal));
					float reliefScale = PackParams.z;
					float2 depthDir = (eyeTangent.xy / max(eyeTangent.z, 0.3)) * reliefScale;
					depthDir *= saturate(1.0 - input.pos.w / 2500.0);	// fade out at range, it only shimmers there
					float depthLength = length(depthDir);
					if (depthLength > reliefScale)
						depthDir *= reliefScale / depthLength;

					const int numSteps = 8;
					float stepSize = 1.0 / (float)numSteps;
					float prevDiff = packHeight(uv, uvDx, uvDy) - 1.0;
					float hitDepth = 0.5;
					for (int i = 1; i <= numSteps; i++)
					{
						float rayDepth = i * stepSize;
						float2 sampleUV = uv + depthDir * rayDepth;
						float diff = packHeight(sampleUV, uvDx, uvDy) - (1.0 - rayDepth);
						if (diff >= 0.0)
						{
							// Refine between the last two samples so the displacement is continuous.
							float t = prevDiff / max(prevDiff - diff, 1e-4);
							hitDepth = rayDepth - stepSize * (1.0 - t);
							break;
						}
						prevDiff = diff;
					}
					uv += depthDir * hitDepth;	// the mortar (height 0) stays put, raised texels move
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
					float reliefStrength = saturate(PackParams.y) * 0.8;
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

				if ((input.flags & 1) != 0) // Lightmap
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
