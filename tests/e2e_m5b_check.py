#!/usr/bin/env python3
"""Receptor/verificador de ponta a ponta do 5b (substitui o 5a nos ensaios).
uso: e2e_check.py PORTA DURACAO_S DIR_SAIDA   (DIR_SAIDA contém verdade_terreno.jsonl)"""
import json, socket, sys, time, collections

porta, duracao, dirs = int(sys.argv[1]), float(sys.argv[2]), sys.argv[3]
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 64 << 20)
s.bind(("127.0.0.1", porta))
s.settimeout(0.5)
brutos, fim = [], time.time() + duracao
while time.time() < fim:
    try:
        brutos.append(s.recv(2048))
    except socket.timeout:
        pass

falhas = []
def ok(cond, msg):
    print(("  ok     " if cond else "  FALHOU ") + msg)
    if not cond: falhas.append(msg)

pk = [json.loads(b) for b in brutos]
print(f"{len(pk)} pacotes recebidos")
ok(all(set(p) == {"versao","tipo","idUC","seq","tsMs","codigoEvento","tensaoV"} and p["tipo"] == "TELEMETRIA" and p["versao"] == 1 for p in pk),
   "formato de 100% dos pacotes (campos do Apêndice A)")
ok(max(len(b) for b in brutos) <= 256, f"tamanho máximo {max(len(b) for b in brutos)} B <= 256 (RI-01)")
seqs = [p["seq"] for p in pk]
ok(seqs == list(range(1, len(pk) + 1)), "seq global crescente de 1 em 1, sem perda nem reordenação")
ts = [p["tsMs"] for p in pk]
ok(all(a <= b for a, b in zip(ts, ts[1:])), "tsMs monotônico")

# taxa base antes de qualquer evento (RG-02: 5.000 +- 50 pkt/s)
verdade = [json.loads(l) for l in open(dirs + "/verdade_terreno.jsonl")]
cri = [v for v in verdade if v["acao"] == "CRIAR"][0]
apa = [v for v in verdade if v["acao"] == "APAGAR"][0]
tc, td, D = cri["tMs"], apa["tMs"], 5000
base = [p for p in pk if 500 <= p["tsMs"] < min(tc, 3000)]
dur = (min(tc, 3000) - 500) / 1000.0
taxa = len(base) / dur
ok(abs(taxa - 5000) <= 100, f"taxa base = {taxa:.0f} pkt/s (5.000 +- 100 neste intervalo curto)")

afet = set(cri["ucs"])
print(f"evento 1: {len(afet)} UCs afetadas, criado em {tc} ms, apagado em {td} ms")
ok(all(p["codigoEvento"] == 0 for p in pk if p["tsMs"] < tc), "nenhum código != 0 antes da criação")
ok(all(p["idUC"] in afet for p in pk if p["codigoEvento"] not in (0,)), "só UCs da verdade-terreno enviam código != 0")
ok(all(p["codigoEvento"] in (0, 1) for p in pk), "só códigos 0 e 1 (sem ruído)")

# criação: primeiro pacote com código 1 de cada UC dentro de Tdisp (+ folga)
primeiro = {}
for p in pk:
    if p["codigoEvento"] == 1 and p["idUC"] in afet and p["idUC"] not in primeiro:
        primeiro[p["idUC"]] = p["tsMs"] - tc
ok(len(primeiro) == len(afet), f"100% das UCs afetadas enviaram código 1 ({len(primeiro)}/{len(afet)})")
ok(all(0 <= d <= D + 60 for d in primeiro.values()), f"primeiro pacote em [0, Tdisp+60 ms]; máx = {max(primeiro.values())} ms (RG-05)")
# dispersão dos pacotes IMEDIATOS: contagem de código 1 por segundo após a criação
hist = collections.Counter((p["tsMs"] - tc) // 1000 for p in pk if p["codigoEvento"] == 1 and 0 <= p["tsMs"] - tc < D)
n = len(afet)
esperado = n / 5 + n / 60   # imediatos + periódicos (1/60 por segundo)
ok(all(abs(hist[k] - esperado) < 0.12 * esperado for k in range(5)), f"dispersão ~uniforme por segundo: {[hist[k] for k in range(5)]} (esperado ~{esperado:.0f})")
ok(max(p["tsMs"] for p in pk if p["codigoEvento"] == 1) <= td + 60 + 0, "nenhum código 1 depois da remoção (+60 ms)")

# remoção: primeiro pacote com código 0 de cada UC dentro de Tdisp
prim0 = {}
for p in pk:
    if p["tsMs"] >= td and p["idUC"] in afet and p["codigoEvento"] == 0 and p["idUC"] not in prim0:
        prim0[p["idUC"]] = p["tsMs"] - td
ok(len(prim0) == len(afet) and max(prim0.values()) <= D + 60, f"100% das UCs voltaram a código 0 em <= Tdisp+60 ms (máx {max(prim0.values())} ms)")
sys.exit(1 if falhas else 0)
