# Modelo (mockup) da placa ES3C28P para desenhar o case.
# Medidas do desenho do fabricante "ES3C28P_Size.pdf" (lcdwiki, rev V1.0 2025-06-11).
#
# Sistema de coordenadas (mm), olhando a placa DE FRENTE (tela para cima, +Z):
#   X = largura 0..50 (esquerda -> direita)
#   Y = comprimento 0..86 (Y=0 borda do USB-C, Y=86 borda da antena)
#   Z = 0 face de tras da PCB, 1.6 face da frente; tela de 1.6 a 5.9; componentes de tras ate -4.7
# Rodar: python3 mockup_es3c28p.py  -> gera ES3C28P_mockup.stl, ES3C28P_pecas.glb e STLs separados
import numpy as np, trimesh
from manifold3d import Manifold, CrossSection, JoinType

W, L, T = 50.0, 86.0, 1.6          # PCB
R_CANTO = 3.5
FURO_D, FURO_M = 3.2, 4.0           # furos de fixacao: diametro e distancia das bordas (78 x 42)

def caixa(x0, y0, z0, x1, y1, z1):
    return Manifold.cube([x1 - x0, y1 - y0, z1 - z0]).translate([x0, y0, z0])

def cil(x, y, z0, z1, d, n=48):
    return Manifold.cylinder(z1 - z0, d / 2, d / 2, n).translate([x, y, z0])

def placa_arredondada(w, l, r, z0, z1):
    cs = CrossSection.square([w - 2 * r, l - 2 * r]).translate([r, r]).offset(r, JoinType.Round, 2.0, 48)
    return Manifold.extrude(cs, z1 - z0).translate([0, 0, z0])

pecas = {}   # nome -> (Manifold, cor RGBA)

# ---------------- PCB com os 4 furos ----------------
pcb = placa_arredondada(W, L, R_CANTO, 0, T)
for fx in (FURO_M, W - FURO_M):
    for fy in (FURO_M, L - FURO_M):
        pcb = pcb - cil(fx, fy, -1, T + 1, FURO_D)
furo_mic = cil(40.0, 82.0, -1, T + 1, 1.0)          # furo do microfone (MEMS por baixo)
pcb = pcb - furo_mic
pecas["pcb"] = (pcb, [20, 20, 25, 255])

# ---------------- tela (frente) ----------------
# modulo LCD+toque 50 x 69,2, comeca 8,22 mm abaixo da borda da antena; pilha 4,3 mm sobre a PCB
TELA_Y1 = L - 8.22; TELA_Y0 = TELA_Y1 - 69.2
pecas["tela"] = (caixa(0, TELA_Y0, T, W, TELA_Y1, 5.9), [235, 235, 235, 255])
# area ativa 43,2 x 57,6: 11,12 mm da borda de cima, 3,5 mm da borda direita (marcada 0,05 mm acima)
AA_Y1 = L - 11.12; AA_X1 = W - 3.5
pecas["area_ativa"] = (caixa(AA_X1 - 43.2, AA_Y1 - 57.6, 5.9, AA_X1, AA_Y1, 5.95), [10, 40, 90, 255])

# ---------------- verso: conectores (vista de tras espelhada para X da frente) ----------------
H_CON = 4.0       # altura dos conectores 1,25 mm deitados (estimada)
def con_borda_dir(yc, comp, prof=5.8):   # conector na borda X=50 (na vista de tras fica a esquerda)
    return caixa(W - prof, yc - comp / 2, -H_CON, W + 0.3, yc + comp / 2, 0)
def con_borda_esq(yc, comp, prof=5.3):   # conector na borda X=0
    return caixa(-0.3, yc - comp / 2, -H_CON, prof, yc + comp / 2, 0)

pecas["con_IO21_IO14_IO3_IO2"] = (con_borda_dir(L - 18.25, 8.0), [240, 240, 240, 255])
pecas["con_I2C"] = (con_borda_dir(L - (18.25 + 17.85), 8.0), [240, 240, 240, 255])
pecas["con_alto_falante"] = (con_borda_dir(L - (18.25 + 17.85 + 13.55), 5.5, 4.6), [240, 240, 240, 255])
pecas["con_UART"] = (con_borda_esq(L - (35.03 + 15.97), 8.0), [240, 240, 240, 255])
BAT_Y = L - (35.03 + 15.97 + 11.82)
pecas["con_bateria"] = (caixa(5.18 - 3.0, BAT_Y - 2.8, -H_CON, 5.18 + 3.0, BAT_Y + 2.8, 0), [240, 240, 240, 255])

# microSD (push-push): 35,03 mm da borda de cima, entra pela borda X=0
SD_Y = L - 35.03
pecas["microSD"] = (caixa(-0.5, SD_Y - 7.7, -1.9, 17.2, SD_Y + 7.7, 0), [180, 180, 185, 255])
pecas["cartao_microSD"] = (caixa(-2.5, SD_Y - 5.5, -1.5, 12.0, SD_Y + 5.5, -0.8), [40, 40, 120, 255])

# USB-C: centro X=25, na borda Y=0 (sai ~0,6 mm), 9 x 7,5 x 3,2
pecas["usb_c"] = (caixa(25 - 4.5, -0.6, -3.2, 25 + 4.5, 6.9, 0), [200, 200, 205, 255])
# botoes RESET (X=36,57) e BOOT (X=13,43) a 3,26 mm da borda do USB, apertados por tras
for nome, bx in (("botao_RESET", W - 13.43), ("botao_BOOT", 13.43)):
    pecas[nome] = (caixa(bx - 2.0, 3.26 - 1.5, -1.6, bx + 2.0, 3.26 + 1.5, 0) + cil(bx, 3.26, -2.2, -1.6, 1.6), [150, 150, 150, 255])
# microfone MEMS (por baixo, furo na PCB em X=40, Y=82)
pecas["microfone"] = (caixa(40 - 1.75, 82 - 1.35, -1.0, 40 + 1.75, 82 + 1.35, 0), [120, 120, 120, 255])
# antena de PCB (sem metal por perto): marcada como faixa fina no verso
pecas["antena_zona"] = (caixa(17.7, L - 7.5, -0.05, 32.6, L - 2.5, 0), [200, 160, 40, 255])
# volume dos demais componentes do verso (altura maxima 4,7 mm pelo desenho)
pecas["volume_componentes_verso"] = (caixa(7, 10, -4.7, 43, 70, 0) - cil(25, 40, -10, 10, 0.1), [60, 120, 60, 90])

def para_trimesh(m, cor):
    mesh = m.to_mesh()
    t = trimesh.Trimesh(vertices=np.array(mesh.vert_properties)[:, :3], faces=np.array(mesh.tri_verts), process=False)
    t.visual.face_colors = cor
    return t

if __name__ == "__main__":
    import os
    out = os.path.dirname(os.path.abspath(__file__))
    cena = trimesh.Scene()
    total = Manifold()
    for nome, (m, cor) in pecas.items():
        cena.add_geometry(para_trimesh(m, cor), node_name=nome)
        if nome != "volume_componentes_verso":
            total = total + m
        para_trimesh(m, cor).export(os.path.join(out, "pecas", nome + ".stl")) if os.path.isdir(os.path.join(out, "pecas")) else None
    para_trimesh(total, [128, 128, 128, 255]).export(os.path.join(out, "ES3C28P_mockup.stl"))
    para_trimesh(total + pecas["volume_componentes_verso"][0], [128, 128, 128, 255]).export(os.path.join(out, "ES3C28P_mockup_com_volume_verso.stl"))
    cena.export(os.path.join(out, "ES3C28P_pecas.glb"))
    print("ok", total.volume())
