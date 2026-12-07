# Módulo 5 (SCTR) – 5a reconhecimento de padrões (CEP) e 5b gerador de pacotes

Tudo em C++17, POSIX/Linux (`sendmmsg`/`recvmmsg`). O 5b simula a telemetria de 300.000 UCs (cidade de 20 x 15 km)
e deixa criar/apagar eventos por região. O 5a recebe a telemetria por UDP, aplica as regras A e B e envia os
alarmes (UDP) ao Módulo 3.

```
5b (gerador) --UDP :6001, 1 pkt/min por UC--> 5a (CEP) --UDP 127.0.0.1:6003, alarmes--> Módulo 3
```

## Estrutura

```
common/  niveis.hpp, topologia.*   geometria (200x150 quarteirões, ladrilhos), planta sintética, CSV, hash
m5b/     selecao.* eventos.* gerador.*  núcleo do 5b (sem Qt)     modulo5b_cli.cpp  5b em console
m5b/ui/  mapa_widget.* interface.* main.cpp interface.ui          GUI Qt6 (grid adaptável por nível)
m5a/     pacote.* config.* serializar.* regra_a.* regra_b.* cep.*  núcleo do 5a
         modulo5a_main.cpp                                         5a em console
config/  cep.json              parâmetros do CEP (Apêndice B do TR-05)
tests/   test_m5b.cpp (68)  test_m5a.cpp (180)  e2e_m5b.sh  integracao.sh  robustez_m5a.sh  build_sem_qt.sh
docs/    TR-05_v1.1_conforme_construido.pdf/.tex (requisitos atualizados)  especificação simplificada v1.0 (original)  TR-05_Modulo5 (versão longa, não atualizada)
```

## Compilar e testar

Só g++ (sem Qt/CMake): `bash tests/build_sem_qt.sh` -> binários em `build/` e roda os testes unitários.
CMake: `cmake -S . -B build && cmake --build build && ctest --test-dir build` (`-DBUILD_GUI=OFF` dispensa o Qt).

Ensaios com processos reais (precisam dos binários em `build/`):
`bash tests/e2e_m5b.sh` (5b -> receptor Python) | `bash tests/integracao.sh` (5b -> 5a -> verificador que faz o papel do M3)
| `bash tests/robustez_m5a.sh` (config/cadastro inválidos, bind, pacotes inválidos, watchdog, SIGINT, fila cheia).

## Executar (3 terminais)

1. 5a:  `./build/modulo5a --config config/cep.json --cadastro cadastro.csv`   (o cadastro vem do 5b)
2. 5b:  `./build/modulo5b_cli --destino 127.0.0.1:6001 --cadastro cadastro.csv`
   comandos: `criar <cod> <x_m> <y_m> <raio_m> [prob]` | `apagar <id>` | `listar` | `status` | `sair`
   Na primeira vez o 5b grava `cadastro.csv`; suba o 5b antes (ou use `--semente` igual nos dois) e inicie o 5a depois.
3. Receptor do M3 (ou `nc -ul 6003`) para ver os alarmes. GUI: `./build/SCTR-modulo5` (aba Emissão -> Iniciar).

Opções do 5a: `--config --cadastro --duracao S --travar T_A:S[:DUR]` (injeta falha para testar o watchdog). Ctrl+C = encerramento limpo.
O 5a imprime a cada 10 s: estado, pacotes recebidos/inválidos por causa, perdas de seq, filas, alarmes enviados e latências máximas.

## Regras implementadas

* **A (quarteirão)**: ATIVO com n >= Nlim = min(Nq, max(Nmin, ceil(pAtiv·Nq))) pacotes de código != 0 distintos na janela
  Tjan = 90 s; ENCERRADO com n < ceil(pEnc·Nq); ATUALIZADO no máx. 1 vez por Tav (500 ms); heartbeat a cada 10 s.
* **B (trafo -> alimentador -> subestação)**: ativa com >= min(Nf, max(2, ceil(X·Nf))) filhos alarmados; encerra abaixo de
  ceil(Xenc·Nf); o alarme pai absorve os filhos (estado ABSORVIDO). Só vale para nós com Nf >= 2.
* Threads: T_RX, T_A, T_B (ciclo 500 ms), T_TX, T_MON; filas SPSC sem bloqueio; fila cheia = descarta e conta.
* Estados do 5a: INICIALIZACAO, OPERACAO, DEGRADADO (T04/T05), ERRO (T03/T06), ENCERRADO (T07).

## Resultados medidos (ambiente de teste: 1 núcleo, tudo no mesmo núcleo)

* Unitários: 68 (5b) + 180 (5a) verificações, 0 falha. ThreadSanitizer: 0 avisos no 5a e no 5b em execução conjunta.
* Integração (evento de 17.775 UCs, 5.000 pkt/s, 33 s): alarmes N1 712/712, N2 76/76, N3 3/3 esperados, nenhum a mais;
  todo alarme aberto foi encerrado (791/791); seq de saída contínua; maior datagrama 436 B (<= 1.472 B).
* Latências máximas observadas: regra A 0,54 ms (RT-02 <= 100 ms), regra B 449 ms (RT-03 <= 700 ms), T_TX 1,4 ms
  (RT-05 <= 20 ms), T_B execução 0,17 ms / jitter 0,18 ms (RT-04 <= 50 ms). T_RX ~280 ns/pacote.
* Robustez (VT-04/VT-08): 14 configs inválidas e 3 cadastros corrompidos -> ERRO nomeando o parâmetro; bind ocupado -> ERRO;
  1.000 pacotes inválidos contados por causa (200 cada), sem alarme espúrio; thread travada -> ERRO (T06) em 2,0 s;
  SIGINT -> encerra em 0,08 s; fila Q1 cheia -> T04 e depois T05, descartes contados, T_RX nunca bloqueia, sem T06.
* Custo com a cidade inteira em alarme (testes): ciclo de T_B ~5 ms, varredura de T_A ~0,8 ms.

## O que NÃO foi verificado

* **A interface Qt não foi compilada** (sem Qt/CMake no ambiente). A lógica do grid está coberta pelos testes do núcleo.
* **Carga plena** (300.000 pkt/min = 5.000 pkt/s base, picos de 20–35 mil pkt/s): medida só a 5 mil pkt/s e em rajadas
  de ~43 mil pkt/s por 1,7 s, em máquina de 1 núcleo. Refazer RT-02..RT-05 na máquina-alvo (multi-núcleo).
* A mensagem de alarme (JSON, Apêndice A do TR-05) é a proposta do 5a; **precisa ser combinada com o Módulo 3**.
* Só Linux. Rede real entre máquinas (perda/reordenação de UDP) não testada; o 5a conta perdas e reordenação por seq.

## Aviso: locale e JSON

Os números decimais dos pacotes são escritos com `std::to_chars` (`common/numfmt.hpp`), independente do idioma do sistema.
Antes isso usava `printf("%.1f")`, que em pt_BR (o Qt aplica o locale do sistema) gera `220,4` e invalida o JSON: o 5a rejeitava
100% dos pacotes (`inval[json=...]`). `tests/test_locale.cpp` reproduz o caso quando um locale com vírgula está instalado.

## Escolhas que divergem do PDF ou do TR-05

* Ao apagar um evento, as UCs voltam ao código 0 (como no PDF), não ao 4 (restauração do TR-05).
* Hash do cadastro: FNV-1a 64 bits (o TR-05 citava SHA-256). `probAfetada` por UC é extra (padrão 100%).
* A GUI cria eventos por quarteirões selecionados; o CLI, por círculo. `tsMs` = ms desde o início da emissão.
