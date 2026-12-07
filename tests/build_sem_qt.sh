#!/bin/bash
# Compila e testa o 5a e o 5b SEM Qt nem CMake (só g++).  Gera os binários em build/.
set -e
cd "$(dirname "$0")/.."
mkdir -p build
FLAGS="-std=c++17 -O2 -Wall -Wextra -Icommon -Im5a -Im5b -pthread"
COMUM="common/topologia.cpp"
B5="m5b/selecao.cpp m5b/eventos.cpp m5b/gerador.cpp"
A5="m5a/pacote.cpp m5a/config.cpp m5a/serializar.cpp m5a/regra_a.cpp m5a/regra_b.cpp m5a/cep.cpp"
g++ $FLAGS m5b/modulo5b_cli.cpp $COMUM $B5 -o build/modulo5b_cli
g++ $FLAGS m5a/modulo5a_main.cpp $COMUM $A5 -o build/modulo5a
g++ $FLAGS tests/test_m5b.cpp $COMUM $B5 -o build/test_m5b
g++ $FLAGS tests/test_m5a.cpp $COMUM $A5 m5b/eventos.cpp -o build/test_m5a
g++ $FLAGS tests/test_locale.cpp $COMUM $B5 m5a/pacote.cpp m5a/serializar.cpp -o build/test_locale
echo "== test_m5b =="; ./build/test_m5b | tail -2
echo "== test_m5a =="; ./build/test_m5a | tail -2
echo "== test_locale (pt_BR/de_DE, se instalado) =="; ./build/test_locale | tail -2
