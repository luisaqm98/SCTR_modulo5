#!/bin/bash
# Ensaios de robustez do 5a (VT-04, VT-08): configuração, cadastro, bind, pacotes inválidos,
# watchdog (T06), SIGINT (T07) e Q1 cheia (T04/T05).
RAIZ="$(cd "$(dirname "$0")/.." && pwd)"
B5B=${1:-$RAIZ/build/modulo5b_cli}; B5A=${2:-$RAIZ/build/modulo5a}; OUT=${3:-/tmp/m5_robustez}
rm -rf "$OUT"; mkdir -p "$OUT"; FALHAS=0
ver() { if [ "$1" = 0 ]; then echo "  ok     $2"; else echo "  FALHOU $2"; FALHAS=$((FALHAS+1)); fi; }
echo sair | "$B5B" --cadastro "$OUT/ok.csv" --saida "$OUT" > /dev/null 2>&1
CAD="$OUT/ok.csv"

echo "[RC-09] configuração inválida: o 5a entra em ERRO e o erro NOMEIA o parâmetro"
while IFS='|' read -r param json; do
  echo "$json" > "$OUT/cfg.json"
  "$B5A" --config "$OUT/cfg.json" --cadastro "$CAD" > "$OUT/cfg.log" 2>&1; rc=$?
  grep -q "'$param'" "$OUT/cfg.log" && grep -q "\[T03\].*ERRO" "$OUT/cfg.log" && [ $rc = 1 ]; ver $? "$param: $json"
done <<'LISTA'
tJanS|{"tJanS": 60}
tJanS|{"tJanS": 5000}
tAvMs|{"tAvMs": 50}
tAvMs|{"tAvMs": 9000}
nMin|{"nMin": 0}
nMin|{"nMin": 25}
pAtiv|{"pAtiv": 1.2}
pEnc|{"pEnc": 0.7}
xAtiv|{"xAtiv": 0}
xEnc|{"xEnc": 0.9}
heartbeatS|{"heartbeatS": 0}
heartbeatS|{"heartbeatS": 90}
portaRx|{"portaRx": 80}
destinoM3|{"destinoM3": "m3.local:6003"}
LISTA

echo "[RC-01] cadastro corrompido: ERRO em 3 de 3"
sed '5d' "$CAD" > "$OUT/c1.csv"                                   # falta uma UC (ids com salto)
python3 - "$CAD" "$OUT/c2.csv" <<'PY'
import sys; L = open(sys.argv[1]).read().split("\n"); c = L[10].split(","); c[4] = "9999"; L[10] = ",".join(c); open(sys.argv[2], "w").write("\n".join(L))
PY
head -c 2000000 "$CAD" > "$OUT/c3.csv"; echo "garbage,sem,formato" >> "$OUT/c3.csv"   # cortado e com lixo
n=0; for i in 1 2 3; do
  "$B5A" --cadastro "$OUT/c$i.csv" > "$OUT/c$i.log" 2>&1; rc=$?
  grep -q "cadastro inválido" "$OUT/c$i.log" && [ $rc = 1 ] && n=$((n+1))
done
[ $n = 3 ]; ver $? "$n de 3 cadastros corrompidos rejeitados com ERRO"

echo "[T03] falha de bind (porta ocupada)"
python3 -c "import socket,time;s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM);s.bind(('0.0.0.0',6001));time.sleep(4)" & OCUPA=$!
sleep 0.5
"$B5A" --cadastro "$CAD" > "$OUT/bind.log" 2>&1; rc=$?
grep -q "falha de bind" "$OUT/bind.log" && [ $rc = 1 ]; ver $? "bind recusado -> ERRO, código de saída 1"
kill $OCUPA 2>/dev/null; wait $OCUPA 2>/dev/null

echo "[RC-02] 1.000 pacotes inválidos: 1.000 descartes contados, nenhuma alteração de estado"
"$B5A" --cadastro "$CAD" --duracao 5 > "$OUT/inv.log" 2>&1 & A=$!
sleep 2
python3 - <<'PY'
import socket
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); d = ("127.0.0.1", 6001)
ruins = [b"nao e json {{", b'{"versao":1,"tipo":"TELEMETRIA","idUC":5,"seq":1,"tsMs":1}',
         b'{"versao":1,"tipo":"TELEMETRIA","idUC":999999,"seq":1,"tsMs":1,"codigoEvento":1}',
         b'{"versao":1,"tipo":"TELEMETRIA","idUC":5,"seq":1,"tsMs":1,"codigoEvento":300}',
         b'{"versao":1,"tipo":"OUTRO","idUC":5,"seq":1,"tsMs":1,"codigoEvento":1}']
for i in range(1000): s.sendto(ruins[i % 5], d)
for i in range(50): s.sendto(b'{"versao":1,"tipo":"TELEMETRIA","idUC":%d,"seq":%d,"tsMs":1,"codigoEvento":0}' % (i, i + 1), d)
PY
wait $A
L=$(grep "rx=" "$OUT/inv.log" | tail -1)
echo "    $L"
echo "$L" | grep -q "rx=1050 ok=50 inval\[json=200 campo=200 uc=200 cod=200 tipo=200\]"; ver $? "1.000 inválidos contados por causa (200 cada) + 50 válidos"
grep "filas" "$OUT/inv.log" | tail -1 | grep -q "N1=0 N2=0 N3=0 N4=0"; ver $? "nenhum alarme gerado por pacotes inválidos"

echo "[RP-06/T06] thread travada: ERRO entre 2 e 3 s"
"$B5A" --cadastro "$CAD" --travar T_A:1 --duracao 20 > "$OUT/wd.log" 2>&1; rc=$?
t1=$(grep "congelando" "$OUT/wd.log" | sed -E 's/^\[ *([0-9.]+) s\].*/\1/'); t2=$(grep "\[T06\]" "$OUT/wd.log" | head -1 | sed -E 's/^\[ *([0-9.]+) s\].*/\1/')
dt=$(python3 -c "print(round($t2 - $t1, 2))"); echo "    congelada em $t1 s; ERRO em $t2 s (dt = $dt s)"
python3 -c "import sys; sys.exit(0 if 2.0 <= $dt <= 3.0 else 1)"; ver $? "T06 entre 2 e 3 s após o congelamento"
[ $rc = 1 ] && grep -q "\[T08\]" "$OUT/wd.log"; ver $? "saída com código 1 após T08 (threads paradas)"

echo "[T07] SIGINT: encerramento limpo em até 2 s"
"$B5A" --cadastro "$CAD" > "$OUT/int.log" 2>&1 & A=$!
sleep 2; t0=$(date +%s.%N); kill -INT $A; wait $A; rc=$?; t1=$(date +%s.%N)
dt=$(python3 -c "print(round($t1 - $t0, 2))"); echo "    encerrou em $dt s"
[ $rc = 0 ] && grep -q "\[T07\].*ENCERRADO" "$OUT/int.log"; ver $? "código 0 e transição T07"
python3 -c "import sys; sys.exit(0 if $dt <= 2.0 else 1)"; ver $? "encerramento em <= 2 s"

echo "[VT-08/T04,T05] T_A pausada por 1,7 s sob 43.000 pkt/s: Q1 enche, T_RX não bloqueia"
( sleep 100 ) | "$B5B" --periodo 7 --ruido 0 --sem-cadastro --saida "$OUT" > "$OUT/b.log" 2>&1 & B=$!
sleep 1
"$B5A" --cadastro "$CAD" --travar T_A:3:1.7 --duracao 17 > "$OUT/q1.log" 2>&1
kill $B 2>/dev/null; pkill -f "sleep 100" 2>/dev/null; wait $B 2>/dev/null
grep -E "\[T0[456]\]" "$OUT/q1.log" | sed 's/^/    /'
grep -q "\[T04\]" "$OUT/q1.log"; ver $? "T04: OPERACAO -> DEGRADADO com Q1 cheia"
grep -q "\[T05\]" "$OUT/q1.log"; ver $? "T05: DEGRADADO -> OPERACAO depois que Q1 esvazia"
! grep -q "\[T06\]" "$OUT/q1.log"; ver $? "pausa < 2 s não aciona o watchdog"
DESC=$(grep "filas" "$OUT/q1.log" | tail -1 | sed -E 's/.*Q1=([0-9]+) .*/\1/'); echo "    descartes em Q1: $DESC"
[ "${DESC:-0}" -gt 0 ]; ver $? "descartes de Q1 contados (o produtor não bloqueou)"
echo; [ $FALHAS = 0 ] && echo "ROBUSTEZ: tudo ok" || echo "ROBUSTEZ: $FALHAS falha(s)"
exit $FALHAS
