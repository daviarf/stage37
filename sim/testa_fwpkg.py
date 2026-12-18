"""referencia: monta com o fm1pkg_make original o pacote de uma variante + banco; testa_fwpkg.js compara com o do site"""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'base' / 'tools'))
import fm1pkg_make as M
R = Path(__file__).resolve().parents[1]; var, bank, out = sys.argv[1:4]
# opcionais: a pasta do modelo dentro de variantes ('' = Pro), a identidade e a placa
sub, prod, board = (sys.argv[4:7] + ['', 'SMK-37 Pro_490101', 'smk37'][len(sys.argv) - 4:]) if len(sys.argv) > 4 else ('', 'SMK-37 Pro_490101', 'smk37')
M.SDK = R / 'toolchain/ac79-sdk'; M.set_board(board)
V = R / 'app/build/variantes' / sub
fw = (V / (var + '.bin')).read_bytes(); b = Path(bank).read_bytes()
at = (len(fw) + 15) & ~15
app = fw + b'\xff' * (at - len(fw)) + b
Path(out).write_bytes(M.ufw(M.flash_image(app, M.KEY), (V / 'ota.bin').read_bytes(), prod))
