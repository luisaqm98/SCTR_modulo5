#!/usr/bin/env python3
"""Faz o papel do Módulo 3: recebe os alarmes do 5a (UDP) e confere, contra a verdade-terreno do 5b
e o cadastro, se os alarmes são exatamente os esperados.
uso: integracao_check.py PORTA DURACAO_S DIR   (DIR tem cadastro.csv, verdade_terreno.jsonl e m5a.log)"""
import json, math, re, socket, sys, time, collections

porta, duracao, d = int(sys.argv[1]), float(sys.argv[2]), sys.argv[3]
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 32 << 20)
s.bind(("127.0.0.1", porta)); s.settimeout(0.5)
bruto, fim = [], time.time() + duracao
while time.time() < fim:
    try: bruto.append(s.recv(4096))
    except socket.timeout: pass

falhas = []
def ok(c, m):
    print(("  ok     " if c else "  FALHOU ") + m)
    if not c: falhas.append(m)
def info(c, m):
    print(("  ATENDE " if c else "  NAO ATENDE ") + m + "  (medido; depende da máquina)")

teto = lambda v: math.ceil(v - 1e-9)
msgs = [json.loads(b) for b in bruto]
print(f"{len(msgs)} datagramas de alarme recebidos")

# --- formato (RI-02) -------------------------------------------------------------------------
fmt = {1: "Q-%06d", 2: "T-%04d", 3: "F-%03d", 4: "S-%02d"}
base = {"versao", "tipo", "idAlarme", "regra", "nivel", "idNo", "codigoEvento", "estado", "seq", "tsMs", "x", "y"}
bem = True
for m in msgs:
    esperado = set(base)
    if m["nivel"] == 1: esperado |= {"nAfetadas", "nTotal"}
    if m["estado"] != "ENCERRADO": esperado.add("idsUC" if m["nivel"] == 1 else "idsFilhos")
    bem &= (set(m) == esperado and m["tipo"] == "ALARME" and m["versao"] == 1 and m["regra"] == ("A" if m["nivel"] == 1 else "B")
            and m["estado"] in ("ATIVO", "ATUALIZADO", "ENCERRADO") and re.fullmatch(r"[QTFS]-\d+", m["idNo"]) is not None)
ok(bem, "formato de 100% dos alarmes (campos do Apêndice A)")
ok(max(len(b) for b in bruto) <= 1472, f"maior datagrama = {max(len(b) for b in bruto)} B <= 1.472 (RI-02)")
ok([m["seq"] for m in msgs] == list(range(1, len(msgs) + 1)), "seq de saída contínua, sem perda nem reordenação")

# --- cadastro e verdade-terreno -----------------------------------------------------------
Q, T, F, S, QN = {}, {}, {}, {}, collections.Counter()
for ln in open(d + "/cadastro.csv").read().split("\n")[1:]:
    if not ln: continue
    u, x, y, q, t, f, sb = ln.split(",")
    u, q = int(u), int(q); Q[u] = q; T[q] = int(t); F[q] = int(f); S[q] = int(sb); QN[q] += 1
verdade = [json.loads(l) for l in open(d + "/verdade_terreno.jsonl")]
cri = [v for v in verdade if v["acao"] == "CRIAR"][0]
afet = set(cri["ucs"])
cod = cri["codigo"]
cnt = collections.Counter(Q[u] for u in afet)
E1 = {q for q, c in cnt.items() if c >= min(QN[q], max(3, teto(0.5 * QN[q])))}
lim = lambda Nf: min(Nf, max(2, teto(0.6 * Nf)))
def sobe(filhos_ativos, pai_de, existentes):
    nf = collections.Counter(pai_de[x] for x in existentes)
    c = collections.Counter(pai_de[x] for x in filhos_ativos)
    return {p for p in nf if nf[p] >= 2 and c[p] >= lim(nf[p])}
tq = {q: T[q] for q in QN}
Et = sobe(E1, tq, set(QN))
tf = {}; ts = {}
for q in QN: tf[T[q]] = F[q]; ts[F[q]] = S[q]
Ef = sobe(Et, tf, set(tf))
Es = sobe(Ef, ts, set(ts))
print(f"evento 1: código {cod}, {len(afet)} UCs; esperado: {len(E1)} alarmes N1, {len(Et)} N2, {len(Ef)} N3, {len(Es)} N4")

got = {n: set() for n in (1, 2, 3, 4)}
ids_no = collections.defaultdict(set)
for m in msgs:
    if m["estado"] == "ATIVO":
        got[m["nivel"]].add(int(m["idNo"][2:]))
    ids_no[(m["nivel"], m["idNo"])].add(m["idAlarme"])
ok(got[1] == E1, f"alarmes de nível 1 = quarteirões com >= Nlim UCs afetadas ({len(got[1])} de {len(E1)} esperados, nenhum a mais)")
ok(got[2] == Et and got[3] == Ef and got[4] == Es, f"níveis 2, 3 e 4 = esperado pela regra B ({len(got[2])}/{len(Et)}, {len(got[3])}/{len(Ef)}, {len(got[4])}/{len(Es)})")
ok(all(set(m["codigoEvento"] for m in msgs) == {cod} for _ in [0]), f"todos os alarmes têm o código do evento ({cod})")

# listas de UCs: só UCs afetadas e do quarteirão certo (RC-04)
bom = True
for m in msgs:
    if m["nivel"] == 1 and m["estado"] != "ENCERRADO":
        q = int(m["idNo"][2:])
        bom &= all(u in afet and Q[u] == q for u in m["idsUC"]) and m["nAfetadas"] == len(m["idsUC"]) and m["nTotal"] == QN[q]
ok(bom, "idsUC de cada alarme de nível 1: só UCs afetadas do próprio quarteirão (nAfetadas e nTotal coerentes)")
ativ = {}
filhos_ok = True
for m in msgs:
    if m["estado"] == "ATIVO": ativ[m["idAlarme"]] = m
    if m["nivel"] > 1 and m["estado"] != "ENCERRADO":
        filhos_ok &= all(i in ativ and ativ[i]["nivel"] == m["nivel"] - 1 for i in m["idsFilhos"])
ok(filhos_ok, "idsFilhos de cada alarme B apontam para alarmes do nível abaixo já emitidos")
ids = [m["idAlarme"] for m in msgs if m["estado"] == "ATIVO"]
primeiros = {}
for m in msgs:
    if m["estado"] == "ATIVO": primeiros.setdefault(m["idAlarme"], m["tsMs"])
ok(len(set(ids)) == len({(m["nivel"], m["idNo"]) for m in msgs if m["estado"] == "ATIVO"}), "idAlarme único por alarme (reemissões do mesmo alarme repetem o id)")

# encerramento: sem alarme residual
fins = collections.Counter(m["idAlarme"] for m in msgs if m["estado"] == "ENCERRADO")
ok(all(i in fins for i in set(ids)), f"todo alarme aberto foi encerrado ({len(set(ids))} abertos, {len(fins)} encerrados): sem alarme residual (RC-06)")
ok(all(c == 1 for c in fins.values()), "cada alarme encerrado exatamente uma vez")
ult = {}
for m in msgs: ult[m["idAlarme"]] = m["estado"]
ok(all(v == "ENCERRADO" for v in ult.values()), "o último pacote de todo alarme é ENCERRADO")

# --- métricas do próprio 5a (RT-xx) --------------------------------------------------------
log = open(d + "/m5a.log", encoding="utf8").read()
lat = re.findall(r"regraA=([\d.]+) ms.*?regraB=([\d.]+) ms.*?T_TX=([\d.]+) ms.*?exec=([\d.]+) ms jitter=([\d.]+) ms", log)
if lat:
    a, b, tx, ex, jt = map(float, lat[-1])
    print(f"  latências máximas medidas pelo 5a: regra A {a} ms, regra B {b} ms, T_TX {tx} ms, T_B exec {ex} ms, jitter {jt} ms")
    info(a <= 100, "RT-02: alarme da regra A enfileirado em <= 100 ms")
    info(b <= 700, "RT-03: alarme da regra B enfileirado em <= 700 ms")
    info(tx <= 20, "RT-05: T_TX envia em <= 20 ms do enfileiramento")
    info(ex <= 50 and jt <= 50, "RT-04: T_B com execução <= 50 ms e jitter <= 50 ms")
else:
    ok(False, "estatísticas finais não encontradas no log do 5a")
sys.exit(1 if falhas else 0)
