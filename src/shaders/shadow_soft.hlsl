// Borda suave das sombras do SR2Fix: substitui o combinador "intz" do jogo (shadow_combiner_intz, pixel shader de tela
// cheia). Faz o mesmo que o original (posicao do pixel pela profundidade, projecao no mapa de sombras, fade por
// distancia, mascara de stencil) e so troca a leitura do mapa: em vez de 1 leitura projetiva, TAPS leituras num disco
// (espiral de angulo dourado, distribuicao uniforme), cada uma ainda com o PCF 2x2 da placa. Mesmos registradores do
// original (c0, c10, c24-c32, s0-s2); os nossos ficam em c220/c221, que o combinador do jogo nao usa.
// Compilado tres vezes (TAPS = 8, 12, 16) pelo CMake.
#ifndef TAPS
#define TAPS 12
#endif

sampler2D StencilS : register(s0);  // Stencil_MapSampler do jogo
sampler2D ShadowS : register(s1);   // Shadow_MapSampler: D24S8 com comparacao da placa (leitura projetiva)
sampler2D DepthS : register(s2);    // Depth_MapSampler: profundidade da cena

float4 LightAtten : register(c0);       // .w = forca da sombra (V_light_atten)
float4 FadeParams : register(c10);      // Shadow_fade_params
float4 InvViewProj[4] : register(c24);  // Inv_view_proj (linhas usadas como no original)
float4 ShadowMatrix[4] : register(c28); // Shadow_map_matrix
float4 EyePos : register(c32);          // Eye_pos
float4 Soft : register(c220);           // 1/tamanho do mapa, raio em texels, vies por texel de raio, ruido (0/1)

static const float kGolden = 2.39996323;

float4 main(float4 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR {
    // Igual ao original: posicao no mundo a partir da profundidade
    float d = tex2D(DepthS, uv.xy).x;
    float4 h = InvViewProj[0] * uv.z + InvViewProj[1] * uv.w + InvViewProj[2] * d + InvViewProj[3];
    float3 p = h.xyz / h.w;
    float dist = length(p - EyePos.xyz);
    float2 fade = 1 - saturate((dist - FadeParams.yx) * FadeParams.wz);
    float4 sc = ShadowMatrix[0] * p.x + ShadowMatrix[1] * p.y + ShadowMatrix[2] * p.z + ShadowMatrix[3];

    // Disco de leituras, em texels do mapa, girado por pixel quando Soft.w = 1
    float stp = Soft.x * Soft.y * sc.w;  // a leitura e projetiva: o deslocamento vai multiplicado por w
    float rot = Soft.w * frac(sin(dot(vpos, float2(12.9898, 78.233))) * 43758.5453) * 6.2831853;
    float4 c = sc;
    c.z -= Soft.z * Soft.y * sc.w;  // vies extra proporcional ao raio (contra listras em superficies inclinadas)
    float lit = 0;
    [unroll] for (int i = 0; i < TAPS; ++i) {
        float r = sqrt((i + 0.5) / TAPS);
        float a = i * kGolden + rot;
        float2 o = float2(cos(a), sin(a)) * r * stp;
        lit += tex2Dproj(ShadowS, float4(c.xy + o, c.zw)).x;
    }
    lit /= TAPS;

    // Igual ao original daqui para baixo
    float shadow = 1 - (1 - lit) * fade.y;
    float stencil = 1 - (1 - tex2D(StencilS, uv.xy).x) * fade.x;
    return float4((shadow * stencil - 1) * LightAtten.w + 1, (shadow * stencil - 1) * LightAtten.w + 1,
                  (shadow * stencil - 1) * LightAtten.w + 1, 1);
}
