// Gradacao de cor do SR2Fix (estilo SR1: cores mais vivas, ceu claro puxado para roxo) e gradacao so de noite.
// Compilado no build com fxc (ps_2_a: o ps_2_0 so tem 64 instrucoes e a parte da noite nao cabe) e embutido na DLL.
sampler2D s0 : register(s0);
float4 p0 : register(c0);  // x saturacao, y contraste, z exposicao, w forca geral (0..1)
float4 p1 : register(c1);  // rgb cor do ceu, a intensidade do tom no ceu
float4 p2 : register(c2);  // x limiar de brilho do ceu, y suavidade, z vibrancia, w quanto o ceu precisa ser azulado
float4 p3 : register(c3);  // rgb tom das sombras, a intensidade
float4 p4 : register(c4);  // [Night] rgb tom das areas escuras (ja dividido pelo proprio brilho), a intensidade
float4 p6 : register(c6);  // [Night] x 1 - pretos mais fundos
float4 p5 : register(c5);  // [Night] x pretos mais fundos / 0.35, y saturacao, z manter luzes quentes, w peso (forca x hora)

static const float3 kLuma = float3(0.2126, 0.7152, 0.0722);

float4 main(float2 uv : TEXCOORD0) : COLOR {
    float3 orig = tex2D(s0, uv).rgb;
    float3 c = orig * p0.z;
    c = (c - 0.5) * p0.y + 0.5;
    float l = dot(c, kLuma);
    float mx = max(c.r, max(c.g, c.b));
    float mn = min(c.r, min(c.g, c.b));
    float sat = mx - mn;
    // saturacao + vibrancia (realca mais o que esta pouco saturado, sem estourar o que ja e forte)
    c = lerp(l.xxx, c, p0.x * (1.0 + p2.z * (1.0 - sat)));
    // ceu: partes claras e azuladas (ou acinzentadas) ganham o tom, mantendo o brilho
    float bright = smoothstep(p2.x, p2.x + p2.y, l);
    float bluish = saturate(1.0 + (orig.b - max(orig.r, orig.g)) * 4.0 - p2.w);
    float3 tinted = p1.rgb * (l / max(dot(p1.rgb, kLuma), 0.001));
    c = lerp(c, tinted, saturate(p1.a * bright * bluish));
    // sombras levemente tingidas
    float dark = 1.0 - smoothstep(0.0, 0.35, l);
    c = lerp(c, c * p3.rgb * 2.0, p3.a * dark);
    float3 day = lerp(orig, saturate(c), p0.w);
    // noite: sombras azuladas, pretos mais fundos, luzes quentes (amarelo/laranja claros) preservadas
    float ln = dot(day, kLuma);
    float3 n = lerp(ln.xxx, day, p5.y);
    n = lerp(n, p4.rgb * ln, p4.a * saturate(1.0 - ln * 2.0));
    n *= saturate(ln * p5.x + p6.x);  // = lerp(1, saturate(ln / 0.35), pretos)
    float warm = saturate(min((day.r - day.b) * 3.0, (ln - 0.35) * (1.0 / 0.35)));  // claro E quente
    n = lerp(n, day, warm * p5.z);
    return float4(lerp(day, n, p5.w), 1.0);  // o back buffer de 8 bits ja limita a 0..1
}
