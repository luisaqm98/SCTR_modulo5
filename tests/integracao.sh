#!/bin/bash
# Ensaio de integração: 5b (CLI) --UDP:6001--> 5a --UDP:6003--> verificador (faz o papel do Módulo 3)
RAIZ="$(cd "$(dirname "$0")/.." && pwd)"
B5B=${1:-$RAIZ/build/modulo5b_cli}; B5A=${2:-$RAIZ/build/modulo5a}; OUT=${3:-/tmp/m5_integracao}
rm -rf "$OUT"; mkdir -p "$OUT"
python3 "$RAIZ/tests/integracao_check.py" 6003 40 "$OUT" > "$OUT/check.log" 2>&1 & PY=$!
sleep 1
# 5b: grava o cadastro, emite 5.000 pkt/s; evento em t=6 s, apagado em t=20 s
( sleep 6; echo "criar 1 10000 7500 1500"; sleep 14; echo "apagar 1"; sleep 12; echo "status"; echo "sair" ) |
  "$B5B" --periodo 60 --disp 3 --ruido 0 --cadastro "$OUT/cadastro.csv" --saida "$OUT" > "$OUT/m5b.log" 2>&1 & B=$!
sleep 1.5
"$B5A" --config "$RAIZ/config/cep.json" --cadastro "$OUT/cadastro.csv" --duracao 33 > "$OUT/m5a.log" 2>&1
wait $B; wait $PY; RC=$?
echo "=== 5b ==="; grep -E "OK|ERRO|evento=" "$OUT/m5b.log" | head -5
echo "=== 5a (últimas linhas) ==="; grep -E "T0[0-9]|latências|filas|estado=" "$OUT/m5a.log" | tail -7
echo "=== verificação (papel do Módulo 3) ==="; cat "$OUT/check.log"
exit $RC
