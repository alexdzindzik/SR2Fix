// Composicao final do brilho ([PostFX] BloomStrength), no lugar do pixel shader de hdr_bloom_glow_composite.fxo_pc.
// Mesma conta do original (cena + bloom + o maior entre os dois brilhos de letreiros), com o bloom multiplicado.
sampler2D BaseS : register(s0);      // base_sampler: a cena
sampler2D BloomS : register(s1);     // bloom_sampler
sampler2D GlowS : register(s2);      // glow_sampler
sampler2D BaseGlowS : register(s3);  // base_glow_sampler

float4 Strength : register(c221);    // .x = forca do bloom (1 = original)

float4 main(float2 uv : TEXCOORD0) : COLOR {
    float4 glow = tex2D(GlowS, uv);
    float4 c = tex2D(BaseS, uv) + tex2D(BloomS, uv) * Strength.x;
    return c + float4(max(glow.rgb, tex2D(BaseGlowS, uv).rgb), glow.a);
}
