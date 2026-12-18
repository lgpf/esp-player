# Relatorio das tags dos MP3 do cartao do player (so le, nao altera nada).
# Uso:  python relatorio_tags.py E:\MUSICAS
# Gera relatorio_tags.csv (uma linha por faixa) e relatorio_tags.txt (resumo por album)
# na mesma pasta deste script.
import os, sys, csv, struct, collections

def syncsafe(b):
    return (b[0] & 127) << 21 | (b[1] & 127) << 14 | (b[2] & 127) << 7 | (b[3] & 127)

def texto(data):
    if not data:
        return ""
    enc, raw = data[0], data[1:]
    try:
        if enc == 0:
            s = raw.decode("latin-1")
        elif enc == 1:
            s = raw.decode("utf-16")
        elif enc == 2:
            s = raw.decode("utf-16-be")
        else:
            s = raw.decode("utf-8")
    except Exception:
        s = raw.decode("latin-1", "replace")
    return s.split("\x00")[0].strip()

def id3v2(f):
    h = f.read(10)
    if len(h) < 10 or h[:3] != b"ID3":
        return None, {}
    ver, flags, size = h[3], h[5], syncsafe(h[6:10])
    data = f.read(size)
    out, p = {}, 0
    if flags & 0x40 and ver >= 3:                      # cabecalho estendido
        ext = syncsafe(data[:4]) if ver == 4 else struct.unpack(">I", data[:4])[0] + 4
        p = ext
    ids = {"TIT2": "titulo", "TPE1": "artista", "TALB": "album", "TRCK": "faixa", "TYER": "ano", "TDRC": "ano",
           "TT2": "titulo", "TP1": "artista", "TAL": "album", "TRK": "faixa", "TYE": "ano"}
    while p < len(data):
        if ver == 2:
            if p + 6 > len(data) or data[p] == 0:
                break
            fid = data[p:p + 3].decode("latin-1", "replace")
            fl = data[p + 3] << 16 | data[p + 4] << 8 | data[p + 5]
            body = data[p + 6:p + 6 + fl]; p += 6 + fl
        else:
            if p + 10 > len(data) or data[p] == 0:
                break
            fid = data[p:p + 4].decode("latin-1", "replace")
            fl = syncsafe(data[p + 4:p + 8]) if ver == 4 else struct.unpack(">I", data[p + 4:p + 8])[0]
            body = data[p + 10:p + 10 + fl]; p += 10 + fl
        if fl <= 0:
            break
        if fid in ids and ids[fid] not in out:
            out[ids[fid]] = texto(body)
        if fid in ("APIC", "PIC"):
            out["capa"] = "sim"
    return "2.%d" % ver, out

def id3v1(f):
    try:
        f.seek(-128, 2)
        t = f.read(128)
    except OSError:
        return {}
    if t[:3] != b"TAG":
        return {}
    g = lambda a, b: t[a:b].split(b"\x00")[0].decode("latin-1", "replace").strip()
    out = {"titulo": g(3, 33), "artista": g(33, 63), "album": g(63, 93), "ano": g(93, 97)}
    if t[125] == 0 and t[126]:
        out["faixa"] = str(t[126])
    return {k: v for k, v in out.items() if v}

def main():
    raiz = sys.argv[1] if len(sys.argv) > 1 else r"E:\MUSICAS"
    aqui = os.path.dirname(os.path.abspath(__file__))
    linhas = []
    for d, dirs, files in os.walk(raiz):
        dirs.sort(); files.sort()
        for n in files:
            if not n.lower().endswith(".mp3"):
                continue
            caminho = os.path.join(d, n)
            v2, t2, t1 = None, {}, {}
            try:
                with open(caminho, "rb") as f:
                    v2, t2 = id3v2(f)
                    t1 = id3v1(f)
            except Exception as e:
                t2 = {"erro": str(e)}
            tags = dict(t1); tags.update({k: v for k, v in t2.items() if v})
            tem = bool(tags.get("titulo"))
            linhas.append({
                "pasta": os.path.relpath(d, raiz), "arquivo": n,
                "id3v2": v2 or "", "id3v1": "sim" if t1 else "",
                "titulo": tags.get("titulo", ""), "artista": tags.get("artista", ""), "album": tags.get("album", ""),
                "faixa": tags.get("faixa", ""), "ano": tags.get("ano", ""), "capa": tags.get("capa", ""),
                "situacao": ("OK" if tem and tags.get("artista") else "SEM ARTISTA" if tem else "SEM TAG") + (" (so v1)" if tem and not v2 else ""),
                "erro": t2.get("erro", ""),
            })
    campos = ["pasta", "arquivo", "situacao", "id3v2", "id3v1", "titulo", "artista", "album", "faixa", "ano", "capa", "erro"]
    with open(os.path.join(aqui, "relatorio_tags.csv"), "w", newline="", encoding="utf-8-sig") as f:
        w = csv.DictWriter(f, campos, delimiter=";"); w.writeheader(); w.writerows(linhas)
    alb = collections.OrderedDict()
    for l in linhas:
        alb.setdefault(l["pasta"], collections.Counter())[l["situacao"]] += 1
    tot = collections.Counter(l["situacao"] for l in linhas)
    with open(os.path.join(aqui, "relatorio_tags.txt"), "w", encoding="utf-8") as f:
        f.write("Faixas: %d\n" % len(linhas))
        for k, v in tot.most_common():
            f.write("  %-22s %d\n" % (k, v))
        f.write("\nPor pasta (OK / sem artista / sem tag / so v1):\n")
        for p, c in alb.items():
            ok = c["OK"] + c["OK (so v1)"]; sa = c["SEM ARTISTA"] + c["SEM ARTISTA (so v1)"]; st = c["SEM TAG"]
            v1 = c["OK (so v1)"] + c["SEM ARTISTA (so v1)"]
            marca = "" if st == 0 and sa == 0 else "  <--"
            f.write("%4d %4d %4d %4d  %s%s\n" % (ok, sa, st, v1, p, marca))
    print("Pronto: %d faixas. Veja relatorio_tags.txt e relatorio_tags.csv em %s" % (len(linhas), aqui))

if __name__ == "__main__":
    main()
