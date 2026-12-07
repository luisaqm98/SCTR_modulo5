#!/bin/bash
# Ensaio de ponta a ponta: CLI do 5b -> UDP -> verificador Python (faz o papel do 5a).
CLI=${1:-./build/modulo5b_cli}; OUT=${2:-/tmp/m5b_e2e}; mkdir -p "$OUT"
python3 "$(dirname "$0")/e2e_m5b_check.py" 6001 27 "$OUT" > "$OUT/check.log" 2>&1 &
PY=$!
sleep 1
( sleep 3; echo "criar 1 10000 7500 2000"; sleep 9; echo "apagar 1"; sleep 9
  echo "listar"; echo "status"; sleep 0.5; echo "sair" ) |
  "$CLI" --periodo 60 --disp 5 --ruido 0 --cadastro "$OUT/cadastro.csv" --saida "$OUT" > "$OUT/cli.log"
wait $PY; RC=$?
echo "=== CLI ==="; cat "$OUT/cli.log"; echo "=== verificação ==="; cat "$OUT/check.log"
exit $RC
