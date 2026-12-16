"""Gera as tabelas das noites (item 4) na pasta de arquivos soltos sr2fix_files\\noite.

So le os .vpp_pc originais e a pasta sr2fix_files\\lod (nunca escreve neles). Apagar sr2fix_files\\noite desfaz.
O jogo so usa a pasta com [Night] Tables=1 no sr2fix.ini; com Tables=0 ela e ignorada.

Uso: night_files.py <pasta do jogo> [--sky S] [--bloom B] [--glares G] [--shadows M] [--remove]
Sem --sky/--bloom/--glares/--shadows, os valores vem da secao [Night] do sr2fix.ini do jogo.
  --sky:     A. noite azul-escura (0..1; 0 = como o jogo): luz da lua, ambiente, ceu, neblina, nuvens e tom dos
             trechos Night/EndNight (e night/endnight do clima) misturados em direcao aos valores de NIGHT_TARGET
  --bloom:   B. multiplica o bloom da noite (Amp_Value x B, Bloom_Radius x raiz(B)); 1 = como o jogo
  --glares:  B. multiplica o raio do brilho das lampadas da cidade (postes, holofotes, luminarias); 1 = como o jogo
  --shadows: D. Night_Shadow_Dist (metros) em gameplay_constants.xtbl; 0 = como o jogo (60)
Quando sr2fix_files\\lod tem a mesma tabela (neblina, por do sol), ela e a base: as duas mudancas valem juntas.
Grava tambem _noite.txt com os valores usados; o SR2Fix avisa no log se o ini mudou depois.
"""
import argparse, configparser, math, os, re, shutil, sys
sys.path.insert(0, os.path.dirname(__file__))
import vpp

ap = argparse.ArgumentParser()
ap.add_argument('game')
ap.add_argument('--sky', type=float); ap.add_argument('--bloom', type=float)
ap.add_argument('--glares', type=float); ap.add_argument('--shadows', type=float)
ap.add_argument('--remove', action='store_true')
ap.add_argument('--out', help='pasta de saida (padrao <jogo>\\sr2fix_files\\noite)')
a = ap.parse_args()
root = os.path.join(a.game, 'sr2fix_files')
out = a.out or os.path.join(root, 'noite')
if a.remove:
    shutil.rmtree(out, ignore_errors=True); print('removido', out); sys.exit(0)

# valores: linha de comando > [Night] do ini do jogo > como o jogo
ini = configparser.ConfigParser(inline_comment_prefixes=(';',), strict=False)
ini.optionxform = str.lower
try:
    ini.read(os.path.join(a.game, 'sr2fix.ini'), encoding='utf-8-sig')
except Exception:
    pass
def iniget(key, dflt):
    try: return float(ini.get('Night', key))
    except Exception: return dflt
sky = a.sky if a.sky is not None else iniget('sky', 0.0)
bloom = a.bloom if a.bloom is not None else iniget('bloom', 1.0)
glares = a.glares if a.glares is not None else iniget('glares', 1.0)
shadows = a.shadows if a.shadows is not None else iniget('shadowdistance', 0.0)
sky = min(max(sky, 0.0), 1.0); bloom = min(max(bloom, 0.25), 4.0); glares = min(max(glares, 0.25), 3.0)
shadows = min(max(shadows, 0.0), 500.0)

def num(x):
    return ('%.3f' % x).rstrip('0').rstrip('.') if x != int(x) else '%d' % x

files = {}
for pk in ['common', 'patch']:  # patch tem prioridade, como no jogo
    f, flags, csz, lst = vpp.read(os.path.join(a.game, pk + '.vpp_pc'))
    for nm, off, size, comp in lst:
        if nm.endswith('.xtbl'):
            files[nm.lower()] = (f, off, size, comp, csz)

def load(nm):
    lod = os.path.join(root, 'lod', nm)
    if os.path.isfile(lod):
        return open(lod, 'rb').read(), 'lod'
    f, off, size, comp, csz = files[nm]
    assert comp == -1 and csz == 0xFFFFFFFF, nm + ' comprimido'
    f.seek(off); return f.read(size), 'vpp'

# A: alvo de cada cor/valor no trecho de noite (sky = 1). Tags de time_of_day.xtbl e de weather_time_of_day.xtbl.
NIGHT_TARGET = {
    b'Tod_Light_Color': (150, 170, 215), b'Main_Light_Color': (150, 170, 215),      # lua branco-azulada
    b'Tod_Back_Color': (40, 60, 110), b'Back_Light_Color': (40, 60, 110),
    b'Level_Ambient_Light_Color': (6, 12, 28), b'Level': (6, 12, 28),               # ambiente do cenario
    b'Char_Ambient_Light_Color': (16, 18, 26), b'Char': (16, 18, 26),               # ambiente dos personagens
    b'Pos1': (12, 18, 35), b'Pos2': (45, 50, 85), b'Pos3': (18, 25, 45), b'Pos4': (8, 12, 25),
    b'Sky_Color_1': (12, 18, 35), b'Sky_Color_2': (45, 50, 85), b'Sky_Color_3': (18, 25, 45), b'Sky_Color_4': (8, 12, 25),
    b'Fog_Color_Mid': (30, 36, 55), b'Fog_Color_End': (14, 18, 32), b'Color_Mid': (30, 36, 55), b'Color_End': (14, 18, 32),
    b'Tint_Color': (175, 185, 210),
    b'Moon_Tint_Color': (235, 235, 255),
}
CLOUD_TARGET = {b'Front_Lighting_Color': (70, 70, 95), b'Back_Lighting_Color': (50, 55, 80)}
NIGHT_SCALAR = {b'Tod_Light_Color_Multiplier': 0.8, b'Main_Light_Multiplier': 0.8, b'Saturation': 0.85,
                b'Bleach_Bypass_Strength': 0.2, b'Brightness': 1.05, b'Contrast': 1.3}
NIGHT_SEGMENTS = (b'night', b'endnight')

def mix(v, t, s):
    return v + (t - v) * s

def recolor(blk, table, s):
    def one(m):
        t = table.get(m.group(1))
        if not t: return m.group(0)
        r, g, b = (max(0, min(255, round(mix(int(m.group(i)), tc, s)))) for i, tc in zip((3, 5, 7), t))
        return b'<%s>%s<R>%d</R>%s<G>%d</G>%s<B>%d</B>' % (m.group(1), m.group(2), r, m.group(4), g, m.group(6), b)
    return re.sub(rb'<(\w+)>(\s*)<R>(\d+)</R>(\s*)<G>(\d+)</G>(\s*)<B>(\d+)</B>', one, blk)

def rescalar(blk, table, s):
    def one(m):
        t = table[m.group(1)]
        return b'<%s>%s<' % (m.group(1), num(round(mix(float(m.group(2)), t, s), 3)).encode())
    return re.sub(rb'<(%s)>([^<]*)<' % b'|'.join(table), one, blk)

def night_segments(n, seg_tag, edit):
    def seg(m):
        blk = m.group(0)
        nm = re.search(rb'<Name>([^<]*)</Name>', blk)
        if not nm or nm.group(1).strip().lower() not in NIGHT_SEGMENTS: return blk
        return edit(blk)
    return re.sub(rb'<%s>.*?</%s>' % (seg_tag, seg_tag), seg, n, flags=re.S)

def edit_sky(blk):
    blk = re.sub(rb'<Clouds>.*?</Clouds>', lambda m: recolor(m.group(0), CLOUD_TARGET, sky), blk, flags=re.S)
    # Front/Back_Lighting_Color das montanhas ficam como estao (so as nuvens mudam)
    parts = re.split(rb'(<Clouds>.*?</Clouds>|<Mountains>.*?</Mountains>)', blk, flags=re.S)
    blk = b''.join(p if p.startswith((b'<Clouds>', b'<Mountains>')) else recolor(p, NIGHT_TARGET, sky) for p in parts)
    blk = rescalar(blk, NIGHT_SCALAR, sky)
    # estrelas: brilho maximo vai a 1.0
    blk = re.sub(rb'(<Max_Star_Brightness>\s*<Star_Brightness>)([^<]*)<',
                 lambda m: m.group(1) + num(round(mix(float(m.group(2)), 1.0, sky), 3)).encode() + b'<', blk)
    return blk

def edit_bloom(blk):
    def hdr(m):
        h = re.sub(rb'<Amp_Value>([^<]*)<', lambda mm: b'<Amp_Value>' + num(round(float(mm.group(1)) * bloom, 2)).encode() + b'<', m.group(0))
        return re.sub(rb'<Bloom_Radius>([^<]*)<', lambda mm: b'<Bloom_Radius>' + num(round(float(mm.group(1)) * math.sqrt(bloom), 1)).encode() + b'<', h)
    return re.sub(rb'<HDR>.*?</HDR>', hdr, blk, flags=re.S)

# B: brilhos de lampadas da cidade (nao mexe em sol, farol/freio de carro, sirenes, armas, holofote de busca)
CITY_GLARE = re.compile(rb'^(Level|streetlight|StreetLight|LampGlare|CanLightGlare|TrafficLight|SoftWhiteLight|'
                        rb'SoftRedLight|WhiteGlare|WideGlare|FloorGlare|chandelier)', re.I)

def edit_glares(n):
    count = [0]
    def glare(m):
        blk = m.group(0)
        nm = re.search(rb'<Name>([^<]*)</Name>', blk)
        if not nm or not CITY_GLARE.match(nm.group(1).strip()): return blk
        def corona(cm):
            c = re.sub(rb'<(Max|Fixed_Radius)>([^<]*)<',
                       lambda mm: b'<%s>%s<' % (mm.group(1), num(round(float(mm.group(2)) * glares, 3)).encode()), cm.group(0))
            return c
        new = re.sub(rb'<Corona_Bitmap>.*?</Corona_Bitmap>', corona, blk, flags=re.S)
        if new != blk: count[0] += 1
        return new
    n = re.sub(rb'<Glare>.*?</Glare>', glare, n, flags=re.S)
    return n, count[0]

shutil.rmtree(out, ignore_errors=True)
os.makedirs(out)
done = []
for nm, seg_tag in ((b'time_of_day.xtbl', b'Time_Segment'), (b'weather_time_of_day.xtbl', b'Weather_Time_Segment')):
    if sky <= 0 and bloom == 1.0: break
    b, src = load(nm.decode()); n = b
    if sky > 0: n = night_segments(n, seg_tag, edit_sky)
    if bloom != 1.0: n = night_segments(n, seg_tag, edit_bloom)
    if n != b:
        open(os.path.join(out, nm.decode()), 'wb').write(n); done.append('%s (base %s)' % (nm.decode(), src))
if glares != 1.0:
    b, src = load('glares.xtbl'); n, cnt = edit_glares(b)
    if n != b:
        open(os.path.join(out, 'glares.xtbl'), 'wb').write(n); done.append('glares.xtbl (%d brilhos)' % cnt)
if shadows > 0:
    b, src = load('gameplay_constants.xtbl')
    n = re.sub(rb'<Night_Shadow_Dist>[^<]*<', b'<Night_Shadow_Dist>' + num(shadows).encode() + b'<', b)
    if n != b:
        open(os.path.join(out, 'gameplay_constants.xtbl'), 'wb').write(n); done.append('gameplay_constants.xtbl')
stamp = 'Sky=%s;Bloom=%s;Glares=%s;ShadowDistance=%s' % (num(sky), num(bloom), num(glares), num(shadows))
open(os.path.join(out, '_noite.txt'), 'w').write(stamp + '\n')
print('%s -> %d arquivo(s) em %s: %s' % (stamp, len(done), out, ', '.join(done) or 'nenhum (tudo como o jogo)'))
