import pathlib

p = pathlib.Path("src/SurrealEngine/SurrealEngine/RenderDevice/D3D11/D3D11FileResource.cpp")
b = p.read_bytes()
crlf = b"\r\n" in b
s = b.decode("utf-8").replace("\r\n", "\n")

def rep(s, old, new, label, count=1):
    n = s.count(old)
    if n != count:
        raise SystemExit("FAIL %s: expected %d, found %d" % (label, count, n))
    return s.replace(old, new)

# ---------------------------------------------------------------- helpers, before main
HELPERS = (
"\t\t\t// Sharpening on the finished image. The scene is filtered by MSAA but still upscaled to\n"
"\t\t\t// the panel, and a small contrast adaptive pass over the edges is the cheapest way to make\n"
"\t\t\t// that look resolved instead of soft. It runs on the present pass, so it cannot interact\n"
"\t\t\t// with anything drawn in the scene: the HUD gets exactly the same treatment as the world.\n"
"\t\t\tfloat3 sharpenImage(float2 uv)\n"
"\t\t\t{\n"
"\t\t\t\tfloat w = 0.0, h = 0.0;\n"
"\t\t\t\ttex.GetDimensions(w, h);\n"
"\t\t\t\tfloat2 texel = 1.0 / max(float2(w, h), float2(1.0, 1.0));\n"
"\t\t\t\tfloat3 centre = tex.Sample(samplerTex, uv).rgb;\n"
"\t\t\t\tfloat3 blur = (tex.Sample(samplerTex, uv + float2(0.0, -texel.y)).rgb +\n"
"\t\t\t\t\ttex.Sample(samplerTex, uv + float2(0.0, texel.y)).rgb +\n"
"\t\t\t\t\ttex.Sample(samplerTex, uv + float2(texel.x, 0.0)).rgb +\n"
"\t\t\t\t\ttex.Sample(samplerTex, uv + float2(-texel.x, 0.0)).rgb) * 0.25;\n"
"\t\t\t\treturn saturate(centre + (centre - blur) * 0.45);\n"
"\t\t\t}\n"
"\n"
"\t\t\t// A gentle filmic curve: smoothstep pulled in by strength, so the ends of the range stay\n"
"\t\t\t// where they were and only the middle deepens. A straight multiply cannot do this, which\n"
"\t\t\t// is why the shadows and the highlights of a 1998 game both look flat.\n"
"\t\t\tfloat filmicCurve(float x, float strength)\n"
"\t\t\t{\n"
"\t\t\t\tfloat s = x * x * (3.0 - 2.0 * x);\n"
"\t\t\t\treturn lerp(x, s, strength);\n"
"\t\t\t}\n"
"\n"
"\t\t\tfloat3 gradeImage(float3 c)\n"
"\t\t\t{\n"
"\t\t\t\tc = float3(filmicCurve(c.r, 0.35), filmicCurve(c.g, 0.35), filmicCurve(c.b, 0.35));\n"
"\t\t\t\tfloat luma = dot(c, float3(0.2126, 0.7152, 0.0722));\n"
"\t\t\t\tc = lerp(float3(luma, luma, luma), c, 1.08);\n"
"\t\t\t\t// Warmer where it is bright, cooler where it is dark. Small enough that it reads as\n"
"\t\t\t\t// light rather than as a tint.\n"
"\t\t\t\tc += float3(0.012, 0.005, -0.008) * luma;\n"
"\t\t\t\treturn saturate(c);\n"
"\t\t\t}\n"
"\n"
"\t\t\tfloat3 vignetteImage(float3 c, float2 uv)\n"
"\t\t\t{\n"
"\t\t\t\tfloat2 d = uv - 0.5;\n"
"\t\t\t\treturn c * saturate(1.0 - dot(d, d) * 0.55);\n"
"\t\t\t}\n"
"\n"
"\t\t\tOutput main(Input input)\n"
"\t\t\t{\n"
"\t\t\t\tOutput output;\n"
"\t\t\t\tfloat3 color = gammaCorrect(colorCorrect(tex.Sample(samplerTex, input.texCoord).rgb));")

s = rep(s,
"\t\t\tOutput main(Input input)\n"
"\t\t\t{\n"
"\t\t\t\tOutput output;\n"
"\t\t\t\tfloat3 color = gammaCorrect(colorCorrect(tex.Sample(samplerTex, input.texCoord).rgb));",
HELPERS, "present helpers")

# ---------------------------------------------------------------- apply the chain
s = rep(s,
"#if defined(HDR_MODE)\n"
"\t\t\t\toutput.outColor = float4(linearHdr(color), 1.0f);",
"#if defined(HDR_MODE)\n"
"\t\t\t\toutput.outColor = float4(linearHdr(color), 1.0f);",
"noop anchor")

s = rep(s,
"\t\t\t\tfloat3 color = gammaCorrect(colorCorrect(tex.Sample(samplerTex, input.texCoord).rgb));",
"\t\t\t\t// Sharpened before the colour work, so the grade and the curve are applied to clean\n"
"\t\t\t\t// edges rather than to edges the grade has already softened.\n"
"\t\t\t\tfloat3 color = gammaCorrect(colorCorrect(sharpenImage(input.texCoord)));\n"
"\t\t\t\tcolor = vignetteImage(gradeImage(color), input.texCoord);",
"apply chain")

if crlf:
    s = s.replace("\n", "\r\n")
p.write_bytes(s.encode("utf-8"))
print("present pass graded")
