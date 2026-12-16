"""Refaz as fontes do proprio jogo em 2x ou 4x com borda nitida (sr2fix_files\\fonts_hd). So le os .vpp_pc.

As fontes do jogo sao atlases DXT3/DXT5 pequenos (512x512, letras de ~24 px) que a interface estica 2x em 1440p e 3x
em 4K. Aqui cada atlas e decodificado, o alfa (cobertura da letra) e ampliado e a borda e refeita com largura fixa
em pixels (o alfa e tratado como campo de distancia: o contorno 0.5 fica onde estava). Nenhuma fonte de fora.

Saida: um .sr2font por fonte e escala (cabecalho + DXT5 com mipmaps). O fix troca a textura do jogo pela versao HD
na placa quando o hash dos dados da textura bate com 'src_hash' (qualquer diferenca: fica a original).
Uso: font_hd.py <pasta do jogo> [--out pasta] [--scales 2,4] [--edge 1.0] [--preview pasta] [--remove]
"""
import argparse, os, shutil, struct, sys
import numpy as np
from PIL import Image
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vpp

MAGIC = b'S2FT'
VERSION = 1
FMT_DXT3, FMT_DXT5 = 0x191, 0x192
FOURCC = {FMT_DXT3: b'DXT3', FMT_DXT5: b'DXT5'}
# So as fontes latinas (as asiaticas sao enormes e ficam como estao).
FONTS = ['fnt_body_n', 'fnt_body_s', 'fnt_bodyital_n', 'fnt_bodyital_s', 'fnt_head_n', 'fnt_head_s', 'fnt_cz', 'fnt_cz_s']


def fnv1a64(data):
    # Mesmo hash do fix (FNV-1a 64), em blocos de 8 bytes com numpy seria complicado; o laco em bytes e rapido o
    # bastante para ~0,5 MB por fonte.
    h = 0xcbf29ce484222325
    for b in data:
        h ^= b
        h = (h * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return h


def blocks_to_image(vals, w, h):
    """vals: (N,16) por bloco 4x4, blocos em ordem de linhas -> imagem (h,w)."""
    bw, bh = w // 4, h // 4
    return vals.reshape(bh, bw, 4, 4).transpose(0, 2, 1, 3).reshape(h, w)


def image_to_blocks(img):
    h, w = img.shape
    return img.reshape(h // 4, 4, w // 4, 4).transpose(0, 2, 1, 3).reshape(-1, 16)


def decode_alpha(data, w, h, fmt):
    b = np.frombuffer(data[:w * h], dtype=np.uint8).reshape(-1, 16)
    if fmt == FMT_DXT3:
        lo, hi = b[:, :8] & 15, b[:, :8] >> 4
        a = np.empty((b.shape[0], 16), np.uint8)
        a[:, 0::2], a[:, 1::2] = lo, hi
        a = a.astype(np.float32) * (17.0 / 255.0)
    else:
        a0, a1 = b[:, 0].astype(np.int32), b[:, 1].astype(np.int32)
        bits = np.zeros(b.shape[0], np.uint64)
        for i in range(6):
            bits |= b[:, 2 + i].astype(np.uint64) << np.uint64(8 * i)
        idx = np.stack([((bits >> np.uint64(3 * i)) & np.uint64(7)).astype(np.int32) for i in range(16)], 1)
        pal = np.zeros((b.shape[0], 8), np.int32)
        pal[:, 0], pal[:, 1] = a0, a1
        big = a0 > a1
        for i in range(1, 7):
            pal[:, i + 1] = np.where(big, ((7 - i) * a0 + i * a1) // 7, 0)
        for i in range(1, 5):
            pal[:, i + 1] = np.where(big, pal[:, i + 1], ((5 - i) * a0 + i * a1) // 5)
        pal[:, 6] = np.where(big, pal[:, 6], 0)
        pal[:, 7] = np.where(big, pal[:, 7], 255)
        a = np.take_along_axis(pal, idx, 1).astype(np.float32) / 255.0
    return blocks_to_image(a, w, h)


def letter_color(data, w, h, alpha):
    """Cor das letras onde ha cobertura: 'white' (fontes _n) ou 'black' (fontes _s, a sombra borrada que o jogo
    desenha atras). Outra coisa: None (a fonte fica como esta)."""
    b = np.frombuffer(data[:w * h], dtype=np.uint8).reshape(-1, 16)
    c0 = b[:, 8].astype(np.int32) | (b[:, 9].astype(np.int32) << 8)
    c1 = b[:, 10].astype(np.int32) | (b[:, 11].astype(np.int32) << 8)
    g0, g1 = ((c0 >> 5) & 63) / 63.0, ((c1 >> 5) & 63) / 63.0
    bits = np.zeros(b.shape[0], np.uint32)
    for i in range(4):
        bits |= b[:, 12 + i].astype(np.uint32) << np.uint32(8 * i)
    idx = np.stack([(bits >> np.uint32(2 * i)) & np.uint32(3) for i in range(16)], 1).astype(np.int64)
    pal = np.stack([g0, g1, (2 * g0 + g1) / 3, (g0 + 2 * g1) / 3], 1)
    lum = blocks_to_image(np.take_along_axis(pal, idx, 1), w, h)[alpha > 0.1]
    if lum.size and lum.min() > 0.9:
        return 'white'
    if lum.size and lum.max() < 0.1:
        return 'black'
    return None


def blur(a, sigma):
    if sigma <= 0:
        return a
    r = int(np.ceil(sigma * 3))
    k = np.exp(-0.5 * (np.arange(-r, r + 1) / sigma) ** 2)
    k /= k.sum()
    p = np.pad(a, r, mode='edge')
    p = sum(k[i] * p[:, i:i + a.shape[1]] for i in range(2 * r + 1))
    return sum(k[i] * p[i:i + a.shape[0], :] for i in range(2 * r + 1))


def upscale(a, scale, edge, sigma=0.45):
    """Amplia a cobertura e refaz a borda com 'edge' pixels (da textura nova) de largura."""
    h, w = a.shape
    s = blur(a, sigma)
    up = np.asarray(Image.fromarray(s.astype(np.float32), 'F').resize((w * scale, h * scale), Image.BICUBIC))
    gy, gx = np.gradient(up)
    g = np.sqrt(gx * gx + gy * gy)
    half = np.clip(0.5 * edge * g, 0.02, 0.5)
    x = np.clip((up - (0.5 - half)) / (2 * half), 0, 1)
    out = x * x * (3 - 2 * x)
    # Detalhe fino cujo pico nunca passa de ~0,6 (acentos finos, pontas) sumiria no limiar: ali fica a versao suave.
    # O pico e o maximo da vizinhanca (2 pixels do original), entao a borda das letras normais nao ganha halo.
    weak = dilate(up, 2 * scale) < 0.6
    out = np.where(weak & (up > 0.15), up, out)
    return out


def dilate(a, r):
    """Maximo num quadrado de raio r (separavel)."""
    out = a.copy()
    for axis in (0, 1):
        src = out.copy()
        for d in range(1, r + 1):
            sh = np.roll(src, d, axis); np.maximum(out, sh, out=out)
            sh = np.roll(src, -d, axis); np.maximum(out, sh, out=out)
    return out


def mip_chain(a, levels):
    out = [a]
    for _ in range(levels - 1):
        h, w = out[-1].shape
        out.append(out[-1].reshape(h // 2, 2, w // 2, 2).mean((1, 3)))
    return out


def encode_dxt5(a, white=True):
    """Alfa float (h,w) 0..1 -> DXT5 com cor constante (branca ou preta)."""
    blk = np.clip(np.rint(image_to_blocks(a) * 255), 0, 255).astype(np.int32)
    n = blk.shape[0]
    out = np.zeros((n, 16), np.uint8)
    if white:
        out[:, 8:12] = 0xFF  # cor 0 e 1 = branco; indices 0
    chunk = 65536
    for s in range(0, n, chunk):
        v = blk[s:s + chunk]
        a0, a1 = v.max(1), v.min(1)
        pal = np.empty((v.shape[0], 8), np.int32)
        pal[:, 0], pal[:, 1] = a0, a1
        for i in range(1, 7):
            pal[:, i + 1] = ((7 - i) * a0 + i * a1) // 7
        idx = np.abs(v[:, :, None] - pal[:, None, :]).argmin(2).astype(np.uint64)
        idx[a0 == a1] = 0
        bits = np.zeros(v.shape[0], np.uint64)
        for i in range(16):
            bits |= idx[:, i] << np.uint64(3 * i)
        o = out[s:s + chunk]
        o[:, 0], o[:, 1] = a0, a1
        for i in range(6):
            o[:, 2 + i] = ((bits >> np.uint64(8 * i)) & np.uint64(0xFF)).astype(np.uint8)
    return out.tobytes()


def build(name, peg_hdr, data, scale, edge):
    w, h, fmt = struct.unpack_from('<HHH', peg_hdr, 0x1C)
    if fmt not in FOURCC:
        raise ValueError('%s: formato 0x%x nao suportado' % (name, fmt))
    l0 = data[:w * h]
    a = decode_alpha(l0, w, h, fmt)
    color = letter_color(l0, w, h, a)
    if color is None:
        raise ValueError('%s: cor das letras nao e constante; fonte ignorada' % name)
    if color == 'white':
        hd = upscale(a, scale, edge)
    else:
        # A sombra (_s) e borrada de proposito: so amplia suave, sem refazer a borda.
        hd = np.clip(np.asarray(Image.fromarray(a.astype(np.float32), 'F').resize((w * scale, h * scale),
                                                                                  Image.BICUBIC)), 0, 1)
    levels = int(np.log2(scale)) + 1  # HD, ..., tamanho original
    mips = mip_chain(hd, levels)
    hdr = struct.pack('<4sIQ4sIIIIII', MAGIC, VERSION, fnv1a64(l0), FOURCC[fmt], w, h, scale, w * scale, h * scale,
                      levels)
    body = b''.join(encode_dxt5(m, color == 'white') for m in mips)
    ratio = float(hd.mean() / max(a.mean(), 1e-6))
    return hdr + body, a, hd, ratio, color


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('game')
    ap.add_argument('--out', help='pasta de saida (padrao: <jogo>\\sr2fix_files\\fonts_hd)')
    ap.add_argument('--scales', default='2,4')
    ap.add_argument('--edge', type=float, default=0.0, help='largura da borda em pixels da textura nova (0 = escala/2)')
    ap.add_argument('--preview', help='grava recortes de comparacao (original esticado x HD) nesta pasta')
    ap.add_argument('--remove', action='store_true')
    a = ap.parse_args()
    out = a.out or os.path.join(a.game, 'sr2fix_files', 'fonts_hd')
    if a.remove:
        shutil.rmtree(out, ignore_errors=True)
        print('removido', out)
        return
    pf, _, _, pfiles = vpp.read(os.path.join(a.game, 'pegs.vpp_pc'))
    tf, _, tcsz, tfiles = vpp.read(os.path.join(a.game, 'textures.vpp_pc'))
    peg = {n: (o, s, c) for n, o, s, c in pfiles}
    tex = {n: (o, s, c) for n, o, s, c in tfiles}
    os.makedirs(out, exist_ok=True)
    if a.preview:
        os.makedirs(a.preview, exist_ok=True)
    for scale in [int(x) for x in a.scales.split(',')]:
        edge = a.edge or scale / 2.0
        for name in FONTS:
            p, t = peg.get(name + '.peg_pc'), tex.get(name + '.g_peg_pc')
            if not p or not t or p[2] != -1 or t[2] != -1:
                print('pulada (nao achada ou comprimida):', name)
                continue
            pf.seek(p[0]); hdr = pf.read(p[1])
            tf.seek(t[0]); data = tf.read(t[1])
            try:
                blob, src, hd, ratio, color = build(name, hdr, data, scale, edge)
            except ValueError as e:
                print('pulada:', e)
                continue
            fn = os.path.join(out, '%s_x%d.sr2font' % (name, scale))
            open(fn, 'wb').write(blob)
            print('%s x%d (%s): %dx%d -> %s (%d KB), peso do traco %.3f' % (name, scale, color, src.shape[1],
                                                                          src.shape[0], fn, len(blob) // 1024, ratio))
            if a.preview and name == 'fnt_body_n':
                crop = (slice(96, 160), slice(0, 256))
                o = Image.fromarray((src[crop] * 255).astype(np.uint8)).resize((256 * scale, 64 * scale),
                                                                               Image.BILINEAR)
                hc = Image.fromarray((hd[crop[0].start * scale:crop[0].stop * scale,
                                         crop[1].start * scale:crop[1].stop * scale] * 255).astype(np.uint8))
                both = Image.new('L', (o.width, o.height * 2 + 8), 40)
                both.paste(o, (0, 0)); both.paste(hc, (0, o.height + 8))
                both.save(os.path.join(a.preview, 'fnt_body_n_x%d.png' % scale))


if __name__ == '__main__':
    main()
