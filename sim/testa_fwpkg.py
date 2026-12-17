"""referencia: monta com o fm1pkg_make original o pacote de uma variante + banco; testa_fwpkg.js compara com o do site"""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'base' / 'tools'))
import fm1pkg_make as M
R = Path(__file__).resolve().parents[1]; var, bank, out = sys.argv[1:4]
M.SDK = R / 'toolchain/ac79-sdk'; M.set_board('smk37')
fw = (R / 'app/build/variantes' / (var + '.bin')).read_bytes(); b = Path(bank).read_bytes()
at = (len(fw) + 15) & ~15
app = fw + b'\xff' * (at - len(fw)) + b
Path(out).write_bytes(M.ufw(M.flash_image(app, M.KEY), (R / 'app/build/variantes/ota.bin').read_bytes(), 'SMK-37 Pro_490101'))
