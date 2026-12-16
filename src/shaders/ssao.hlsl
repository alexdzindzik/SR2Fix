// SSAO do SR2Fix: oclusao ambiente em resolucao cheia, a partir da profundidade linear do jogo (metros).
// VS: quadrado de tela cheia. PS_AO: oclusao (estilo Alchemy, com queda por distancia). PS_BLUR: borrao bilateral.
sampler2D DepthS : register(s0);  // profundidade linear (R32F, metros) feita pelo jogo
sampler2D AoS : register(s1);     // oclusao da passada anterior (no borrao)

float4 Screen : register(c0);  // 1/w, 1/h, w, h
float4 Focal : register(c1);   // foco x, y; 1/foco x, y (do proprio jogo)
float4 Params : register(c2);  // raio (m), intensidade, vies, distancia maxima (m)
float4 Blur : register(c3);    // direcao x, y (em texels), forca final (so na ultima passada), 0

struct VsOut {
    float4 pos : POSITION;
    float2 uv : TEXCOORD0;
};

VsOut vs_main(float4 pos : POSITION, float2 uv : TEXCOORD0) {
    VsOut o;
    o.pos = float4(pos.x - Screen.x, pos.y + Screen.y, 0, 1);  // meio pixel do D3D9
    o.uv = uv;
    return o;
}

float3 ViewPos(float2 uv, float z) {
    float2 ndc = uv * float2(2, -2) + float2(-1, 1);
    return float3(ndc * Focal.zw * z, z);
}

float Depth(float2 uv) { return tex2Dlod(DepthS, float4(uv, 0, 0)).r; }

float4 ps_ao(float2 uv : TEXCOORD0) : COLOR {
    float z = Depth(uv);
    if (z <= 0.0 || z > Params.w) return float4(1, z, 0, 1);
    float3 p = ViewPos(uv, z);
    float2 dx = float2(Screen.x, 0), dy = float2(0, Screen.y);
    float3 pr = ViewPos(uv + dx, Depth(uv + dx)) - p;
    float3 pl = p - ViewPos(uv - dx, Depth(uv - dx));
    float3 pd = ViewPos(uv + dy, Depth(uv + dy)) - p;
    float3 pu = p - ViewPos(uv - dy, Depth(uv - dy));
    float3 ex = abs(pr.z) < abs(pl.z) ? pr : pl;
    float3 ey = abs(pd.z) < abs(pu.z) ? pd : pu;
    float3 n = normalize(cross(ex, ey));
    if (dot(n, p) > 0) n = -n;  // virada para a camera

    float rpx = Params.x * Focal.x / z * 0.5 * Screen.z;  // raio em pixels
    rpx = min(rpx, 0.08 * Screen.z);
    if (rpx < 2.0) return float4(1, z, 0, 1);

    // ruido por pixel (gradiente intercalado) para girar o padrao; o borrao limpa
    float2 px = uv * Screen.zw;
    float ang = frac(52.9829189 * frac(dot(px, float2(0.06711056, 0.00583715)))) * 6.2831853;
    float r2 = Params.x * Params.x;
    float occ = 0;
    const int N = 16;
    [unroll] for (int i = 0; i < N; ++i) {
        float t = (i + 0.5) / N;
        float a = ang + i * 2.39996323;
        float2 suv = uv + float2(cos(a), sin(a)) * (t * rpx) * Screen.xy;
        float3 v = ViewPos(suv, Depth(suv)) - p;
        float vv = dot(v, v);
        float fall = saturate(1.0 - vv / r2);
        // cada amostra conta no maximo 1 (amostras coladas no ponto nao viram mancha preta)
        occ += fall * min(1.0, max(0.0, dot(v, n) - Params.z * z) / (vv + 0.01 * z));
    }
    float ao = saturate(1.0 - Params.y * 2.0 * occ / N);
    return float4(ao, z, 0, 1);
}

float4 ps_blur(float2 uv : TEXCOORD0) : COLOR {
    float2 c = tex2Dlod(AoS, float4(uv, 0, 0)).rg;
    float z = c.y;
    float sum = c.x, wsum = 1.0;
    float2 step = Blur.xy * Screen.xy;
    [unroll] for (int i = -4; i <= 4; ++i) {
        if (i == 0) continue;
        float2 s = tex2Dlod(AoS, float4(uv + step * i, 0, 0)).rg;
        float w = exp(-i * i / 8.0) * saturate(1.0 - abs(s.y - z) / (0.03 * z + 0.05));
        sum += s.x * w;
        wsum += w;
    }
    float ao = sum / wsum;
    if (Blur.z > 0) ao = lerp(1.0, ao, Blur.z);
    if (Blur.w > 1.5) ao = frac(z / 10.0);  // conferencia: profundidade em faixas de 10 m
    return float4(ao, z, 0, 1);
}
