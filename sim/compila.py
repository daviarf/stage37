# compila o firmware no Windows com o compilador da JieLi extraido em toolchain/jieli
# (a base so conhece o de Linux). Sem o SDK AC79 nao monta o pacote .fwsc: so compila, liga e mede.
import os, subprocess, sys
from pathlib import Path
RAIZ = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(RAIZ / "base" / "tools"))
import build, fm1pkg_make
TC = RAIZ / "toolchain" / "jieli"
MAPA = {"pi32v2/bin/clang": "pi32/bin/clang.exe", "pi32v2/bin/ld": "pi32/bin/pi32v2-ld.exe",
        "common/bin/objcopy": "pi32/bin/llvm-objcopy.exe", "common/bin/objdump": "pi32/bin/llvm-objdump.exe"}
def tc(tool, *args):
    rel = [str(Path(a).resolve().relative_to(build.ROOT)).replace("\\", "/") if isinstance(a, Path) else a for a in args]
    if tool == "cc":
        tool, rel = "pi32v2/bin/clang", ["-target", "pi32v2", *rel]
    r = subprocess.run([str(TC / MAPA[tool]), *rel], cwd=build.ROOT, capture_output=True, text=True, errors="replace")
    if r.returncode:
        sys.stderr.write(r.stdout[-6000:] + r.stderr[-6000:])
        raise SystemExit(f"build: {tool} falhou: {' '.join(rel)[:300]}")
    if r.stderr.strip():
        sys.stderr.write(r.stderr[-3000:])
    return r.stdout
build.tc = tc
build.use_docker = lambda: False
build.toolchain = lambda: TC
_gen = build.generate
def generate():
    _gen()
    import shutil
    if SEM_BANCO:                             # o site cola o banco depois da imagem (pk_bank_ext)
        (build.GEN / "banco_padrao.h").write_text("static const uint8_t BANCO_PADRAO[] __attribute__((aligned(4))) = {0, 0, 0, 0};\n")
    else:
        shutil.copy(RAIZ / "app" / "build" / "gen" / "banco_padrao.h", build.GEN / "banco_padrao.h")   # feito por gera_banco.js (montar.sh)
build.generate = generate
SDK = os.environ.get("AC79_SDK")
if not SDK:
    fm1pkg_make.sdk_file = lambda rel: b""
    fm1pkg_make.flash_image = lambda img, key: b""
    fm1pkg_make.ufw = lambda *a: b""
    print("aviso: sem o SDK AC79, o pacote .fwsc sai vazio (so compila e mede)")
# variantes: --sem-rhodes, --sem-orgao (o site escolhe a que serve aos timbres do banco)
_rc = build.read_conf
def read_conf(path):
    c = _rc(path)
    c["o2_cflags"] = list(c.get("o2_cflags", [])) + VAR
    c["vendored"] = [v.replace("/", os.sep) for v in c.get("vendored", [])]
    return c
VAR = []
SEM_BANCO = "--sem-banco" in sys.argv
if SEM_BANCO:
    sys.argv.remove("--sem-banco")
    VAR.append("-DPK_BANK_EXT")
for f, d in (("--sem-rhodes", "-DPK_NO_RHODES"), ("--sem-orgao", "-DPK_NO_ORGAN")):
    if f in sys.argv:
        sys.argv.remove(f)
        VAR.append(d)
build.read_conf = read_conf
if "--medir" in sys.argv:                    # so para medir: finge um espaco maior, para ligar mesmo sem caber
    sys.argv.remove("--medir")
    _sb = build.set_board
    def set_board(*a):
        _sb(*a)
        print(f"espaco real do firmware: {build.APP_SLOT} B")
        build.APP_SLOT = 0xF0000
    build.set_board = set_board
sys.argv = ["build.py", str(RAIZ / "app"), "--board", "smk37", *sys.argv[1:]]
sys.exit(build.main())
