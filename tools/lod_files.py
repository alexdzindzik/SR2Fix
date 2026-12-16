"""Gera xtbl com distancias de LOD/fade maiores na pasta de arquivos soltos (sr2fix_files\\lod).

So le os .vpp_pc originais (nunca escreve neles). Apagar a pasta sr2fix_files\\lod desfaz.
Uso: lod_files.py <pasta do jogo> [--vehicle 2.5] [--trees 2.0] [--remove]
  --vehicle: multiplica as distancias de troca de modelo dos veiculos (LOD_Distance; a ultima, de sumir, no maximo 1000 m)
  --trees:   multiplica FadeDistance das arvores (trees.xtbl) e Tree_Fade (time_of_day.xtbl)
  --fog:     afasta a neblina: as distancias do meio e do fim ficam (d - inicio) x fog alem do inicio
             (time_of_day.xtbl e weather_time_of_day.xtbl; fim no maximo 2000 m). 1 = como o jogo
  --sunset:  ceu roxo no por do sol e no anoitecer (Sunset/Dusk e sunset/dusk do clima): as cores do ceu vao para
             rosa (perto do horizonte) e roxo (alto), mantendo o brilho; a neblina pega metade. 0 = como o jogo
"""
import argparse, os, re, shutil, sys
sys.path.insert(0, os.path.dirname(__file__))
import vpp

ap = argparse.ArgumentParser()
ap.add_argument('game'); ap.add_argument('--vehicle', type=float, default=2.5); ap.add_argument('--trees', type=float, default=2.0)
ap.add_argument('--fog', type=float, default=2.0)
ap.add_argument('--sunset', type=float, default=0.5)
ap.add_argument('--remove', action='store_true')
a = ap.parse_args()
out = os.path.join(a.game, 'sr2fix_files', 'lod')
if a.remove:
    shutil.rmtree(out, ignore_errors=True); print('removido', out); sys.exit(0)

def num(x):
    return ('%.1f' % x).rstrip('0').rstrip('.') if x != int(x) else '%d' % x

# patch.vpp_pc tem prioridade sobre common.vpp_pc: a base e a versao que o jogo realmente usa
files = {}
for pk in ['common', 'patch']:
    f, flags, csz, lst = vpp.read(os.path.join(a.game, pk + '.vpp_pc'))
    for nm, off, size, comp in lst:
        if nm.endswith('.xtbl'):
            files[nm.lower()] = (f, off, size, comp, csz, pk)

def load(nm):
    f, off, size, comp, csz, pk = files[nm]
    assert comp == -1 and csz == 0xFFFFFFFF, nm + ' comprimido'
    f.seek(off); return f.read(size)

def lods(m):
    vals = re.findall(rb'<LOD_Distance>([^<]*)</LOD_Distance>', m.group(0))
    new = [float(v) * a.vehicle for v in vals]
    if new: new[-1] = max(float(vals[-1]), min(new[-1], 1000.0))
    it = iter(new)
    return re.sub(rb'<LOD_Distance>[^<]*</LOD_Distance>', lambda _: b'<LOD_Distance>' + num(next(it)).encode() + b'</LOD_Distance>', m.group(0))

PINK, PURPLE = (1.00, 0.55, 0.75), (0.80, 0.55, 1.00)

def tint(rgb, hue, amt):
    # mistura com a cor do tom no mesmo brilho (luma), limitado a 255
    r, g, b = rgb
    L = 0.299 * r + 0.587 * g + 0.114 * b
    hl = 0.299 * hue[0] + 0.587 * hue[1] + 0.114 * hue[2]
    t = [L * h / hl for h in hue]
    return [max(0, min(255, round(c * (1 - amt) + tc * amt))) for c, tc in zip(rgb, t)]

def recolor(blk, tag_hue, amt):
    def one(m):
        hue = tag_hue(m.group(1))
        if not hue: return m.group(0)
        r, g, b = tint([int(m.group(i)) for i in (3, 5, 7)], hue, amt)
        return b'<%s>%s<R>%d</R>%s<G>%d</G>%s<B>%d</B>' % (m.group(1), m.group(2), r, m.group(4), g, m.group(6), b)
    return re.sub(rb'<(\w+)>(\s*)<R>(\d+)</R>(\s*)<G>(\d+)</G>(\s*)<B>(\d+)</B>', one, blk)

def sky_hue(tag):
    if tag in (b'Pos1', b'Pos2', b'Sky_Color_1', b'Sky_Color_2'): return PINK
    if tag in (b'Pos3', b'Pos4', b'Sky_Color_3', b'Sky_Color_4'): return PURPLE
    return None

def sunset(n, seg_tag, names):
    def seg(m):
        blk = m.group(0)
        nm = re.search(rb'<Name>([^<]*)</Name>', blk)
        if not nm or nm.group(1).lower() not in names: return blk
        blk = re.sub(rb'<(Skybox_Colors|Sky_Colors)>.*?</\1>', lambda mm: recolor(mm.group(0), sky_hue, a.sunset), blk, flags=re.S)
        return re.sub(rb'<Fog>.*?</Fog>', lambda mm: recolor(mm.group(0), lambda t: PURPLE if t.startswith(b'Fog_Color') else None, a.sunset / 2), blk, flags=re.S)
    return re.sub(rb'<%s>.*?</%s>' % (seg_tag, seg_tag), seg, n, flags=re.S)

os.makedirs(out, exist_ok=True)
done = []
for nm in sorted(files):
    b = load(nm); n = b
    if a.vehicle != 1.0 and b'<LOD_Distance>' in b:
        n = re.sub(rb'<LODs>.*?</LODs>', lods, n, flags=re.S)
    if a.trees != 1.0 and nm == 'trees.xtbl':
        n = re.sub(rb'<FadeDistance>([^<]*)<', lambda m: b'<FadeDistance>' + num(float(m.group(1)) * a.trees).encode() + b'<', n)
    if a.trees != 1.0 and nm == 'time_of_day.xtbl':
        n = re.sub(rb'<Tree_Fade>([^<]*)<', lambda m: b'<Tree_Fade>' + num(float(m.group(1)) * a.trees).encode() + b'<', n)
    if a.fog != 1.0 and nm in ('time_of_day.xtbl', 'weather_time_of_day.xtbl'):
        def fogblock(m):
            blk = m.group(0)
            st = re.search(rb'<(?:Fog_)?Start_Dist(?:ance)?>([^<]*)<', blk)
            start = float(st.group(1)) if st else 0.0
            def far(mm):
                v = start + (float(mm.group(2)) - start) * a.fog
                if b'End' in mm.group(1): v = min(v, 2000.0)
                return b'<' + mm.group(1) + b'>' + num(round(v, 1)).encode() + b'<'
            return re.sub(rb'<((?:Fog_)?(?:Mid|End)_Dist(?:ance)?)>([^<]*)<', far, blk)
        n = re.sub(rb'<Fog>.*?</Fog>', fogblock, n, flags=re.S)
    if a.sunset > 0 and nm == 'time_of_day.xtbl':
        n = sunset(n, b'Time_Segment', (b'sunset', b'dusk'))
    if a.sunset > 0 and nm == 'weather_time_of_day.xtbl':
        n = sunset(n, b'Weather_Time_Segment', (b'sunset', b'dusk'))
    if n != b:
        open(os.path.join(out, nm), 'wb').write(n); done.append(nm)
print('%d arquivos em %s: %s' % (len(done), out, ', '.join(done)))
