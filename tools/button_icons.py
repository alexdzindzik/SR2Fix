"""Icones A e X do controle: gera bitmap_sheets*.xtbl na pasta de arquivos soltos (sr2fix_files\\icons).

No PC, ui_ctrl_360_btn_a e ui_ctrl_360_btn_x apontam para o desenho da tecla Enter (folha ui_bms_10). Os desenhos
de verdade continuam na folha ui_bms_01 (interface-backend.g_peg_pc), so que sem nome, ao lado de B e Y:
A em (450, 290) e X em (346, 989), 34x34, como B e Y. Este script move as duas entradas para ui_bms_01 com essas
posicoes. So le os .vpp_pc originais. Desfazer: --remove (ou apagar sr2fix_files\\icons).
Uso: button_icons.py <pasta do jogo> [--remove]
"""
import argparse, os, re, shutil, sys
sys.path.insert(0, os.path.dirname(__file__))
import vpp

NEW = {b'ui_ctrl_360_btn_a': (450, 290), b'ui_ctrl_360_btn_x': (346, 989)}

ap = argparse.ArgumentParser()
ap.add_argument('game'); ap.add_argument('--remove', action='store_true')
a = ap.parse_args()
out = os.path.join(a.game, 'sr2fix_files', 'icons')
if a.remove:
    shutil.rmtree(out, ignore_errors=True); print('removido', out); sys.exit(0)

files = {}
for pk in ['common', 'patch']:  # patch tem prioridade
    f, flags, csz, lst = vpp.read(os.path.join(a.game, pk + '.vpp_pc'))
    for nm, off, size, comp in lst:
        if re.fullmatch(r'bitmap_sheets\w*\.xtbl', nm.lower()):
            assert comp == -1 and csz == 0xFFFFFFFF, nm + ' comprimido'
            f.seek(off); files[nm.lower()] = f.read(size)

def fix(b):
    moved = []
    for name, (x, y) in NEW.items():
        m = re.search(rb'[ \t]*<Properties>\s*<Name>' + name + rb'</Name>.*?</Properties>\r?\n', b, re.S)
        assert m, name
        ent = m.group(0)
        assert b'<StartX>810</StartX>' in ent, (name, 'ja nao aponta para o Enter; nada a fazer')
        b = b[:m.start()] + b[m.end():]
        ent = re.sub(rb'<StartX>\d+</StartX>', b'<StartX>%d</StartX>' % x, ent)
        ent = re.sub(rb'<StartY>\d+</StartY>', b'<StartY>%d</StartY>' % y, ent)
        ent = re.sub(rb'<ImageWidth>\d+</ImageWidth>', b'<ImageWidth>34</ImageWidth>', ent)
        ent = re.sub(rb'<ImageHeight>\d+</ImageHeight>', b'<ImageHeight>34</ImageHeight>', ent)
        ent = re.sub(rb'\s*<ImageScale>[^<]*</ImageScale>', b'', ent)
        ent = re.sub(rb'\s*<Clip>[^<]*</Clip>', b'', ent)
        sheet = re.search(rb'<Name>ui_bms_01</Name>\s*<Images>\r?\n', b)
        assert sheet, 'ui_bms_01'
        b = b[:sheet.end()] + ent + b[sheet.end():]
        moved.append(name.decode())
    return b

os.makedirs(out, exist_ok=True)
for nm, b in sorted(files.items()):
    open(os.path.join(out, nm), 'wb').write(fix(b))
print('%d arquivos em %s (A e X -> ui_bms_01): %s' % (len(files), out, ', '.join(sorted(files))))
