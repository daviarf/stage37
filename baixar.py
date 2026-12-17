import urllib.request,urllib.parse,concurrent.futures as C,os
N=[f"{n}{o}" for o in range(0,9) for n in ("C","D#","F#","A")]
N=[n for n in N if n=="A0" or n=="C8" or (n[-1] not in "08")]
J=[(n,v) for n in N for v in (3,9,15)]
def g(j):
    f=f"{j[0]}v{j[1]}.flac"; p="amostras/"+f
    if os.path.exists(p) and os.path.getsize(p)>1000: return
    for _ in range(3):
        try:
            d=urllib.request.urlopen("https://raw.githubusercontent.com/sfzinstruments/SalamanderGrandPiano/master/Samples/"+urllib.parse.quote(f),timeout=60).read()
            open(p,"wb").write(d); return
        except Exception as e: er=e
    return f,str(er)
with C.ThreadPoolExecutor(8) as x: print(len(N),[r for r in x.map(g,J) if r])
